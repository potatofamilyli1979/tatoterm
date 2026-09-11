#include "core/logging.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QTextStream>

#include <cstdio>

namespace
{
// 单个文件的上限。超过就把当前文件改名成 .1（覆盖上一份），重新开一个——
// 只留两代，够查"刚才发生了什么"，也不会无限涨。
constexpr qint64 kMaxBytes = 2 * 1024 * 1024;

QMutex &logMutex()
{
    static QMutex mutex;
    return mutex;
}

QtMessageHandler g_previousHandler = nullptr;

const char *levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "DEBUG";
    case QtInfoMsg:
        return "INFO ";
    case QtWarningMsg:
        return "WARN ";
    case QtCriticalMsg:
        return "ERROR";
    case QtFatalMsg:
        return "FATAL";
    }
    return "?????";
}

void rotateIfNeeded(const QString &path)
{
    QFileInfo info(path);
    if (!info.exists() || info.size() < kMaxBytes)
        return;
    const QString previous = path + QStringLiteral(".1");
    QFile::remove(previous);
    QFile::rename(path, previous);
}

void handler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    // 先照常走原来的处理器（默认是打到 stderr）——装上文件日志不该让开发时
    // 从终端看日志这条路消失。
    if (g_previousHandler != nullptr)
        g_previousHandler(type, context, message);
    else
        std::fputs(qPrintable(QStringLiteral("%1\n").arg(message)), stderr);

    QMutexLocker locker(&logMutex());
    const QString path = logging::logFilePath();
    if (path.isEmpty())
        return;
    rotateIfNeeded(path);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz")) << ' '
        << levelName(type) << ' ';
    // 类别只在不是默认类别时才写，不然每一行都挂一个没信息量的 "default"。
    if (context.category != nullptr && qstrcmp(context.category, "default") != 0)
        out << '[' << context.category << "] ";
    out << message << '\n';
}
} // namespace

QString logging::logDirectory()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        return QString();
    return base + QStringLiteral("/log");
}

QString logging::logFilePath()
{
    const QString dir = logDirectory();
    if (dir.isEmpty())
        return QString();
    return dir + QStringLiteral("/tatoterm.log");
}

void logging::install()
{
    static bool installed = false;
    if (installed)
        return;
    const QString dir = logDirectory();
    if (dir.isEmpty() || !QDir().mkpath(dir)) {
        qWarning() << "[logging] 建不了日志目录，日志只会输出到 stderr:" << dir;
        return;
    }
    installed = true;
    g_previousHandler = qInstallMessageHandler(&handler);
    qInfo().noquote() << QStringLiteral("[logging] 日志文件: %1").arg(logFilePath());
}
