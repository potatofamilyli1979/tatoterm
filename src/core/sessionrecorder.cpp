#include "core/sessionrecorder.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace
{
QString sanitize(const QString &text)
{
    QString result;
    for (const QChar &ch : text) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('-') || ch == QLatin1Char('_') || ch == QLatin1Char('.'))
            result.append(ch);
        else
            result.append(QLatin1Char('_'));
    }
    if (result.size() > 48)
        result = result.left(48);
    return result.isEmpty() ? QStringLiteral("session") : result;
}

QString currentUser()
{
    QString user = qEnvironmentVariable("USER");
    if (user.isEmpty())
        user = qEnvironmentVariable("USERNAME");
    if (user.isEmpty())
        user = QFileInfo(QDir::homePath()).fileName();
    return user;
}
} // namespace

SessionRecorder::SessionRecorder() = default;

SessionRecorder::~SessionRecorder()
{
    stop();
}

bool SessionRecorder::start(const QString &directory, const RecordingMetadata &metadata, int cols, int rows,
                            QString *error)
{
    if (isRecording())
        return false;
    if (error != nullptr)
        error->clear();

    QDir dir(directory);
    if (!dir.exists() && !QDir().mkpath(directory)) {
        if (error != nullptr)
            *error = QCoreApplication::translate("SessionRecorder", "创建录制目录失败：%1").arg(directory);
        return false;
    }
    // 录制可能包含敏感输出：目录 0700、文件 0600。
    QFile::setPermissions(directory, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

    m_metadata = metadata;
    if (m_metadata.startedAtMs == 0)
        m_metadata.startedAtMs = QDateTime::currentMSecsSinceEpoch();
    if (m_metadata.user.isEmpty())
        m_metadata.user = currentUser();
    if (m_metadata.host.isEmpty())
        m_metadata.host = m_metadata.sessionTitle;
    m_cols = cols > 0 ? cols : 80;
    m_rows = rows > 0 ? rows : 24;

    const QString stamp = QDateTime::fromMSecsSinceEpoch(m_metadata.startedAtMs)
                              .toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString name = QStringLiteral("%1-%2-%3.cast")
                             .arg(stamp, sanitize(m_metadata.sessionTitle),
                                  QUuid::createUuid().toString(QUuid::WithoutBraces).left(8));
    m_filePath = dir.filePath(name);
    m_file.setFileName(m_filePath);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr)
            *error = QCoreApplication::translate("SessionRecorder", "无法创建录制文件：%1（%2）").arg(m_filePath, m_file.errorString());
        m_filePath.clear();
        return false;
    }
    QFile::setPermissions(m_filePath, QFile::ReadOwner | QFile::WriteOwner);

    QJsonObject tatoterm;
    tatoterm.insert(QStringLiteral("user"), m_metadata.user);
    tatoterm.insert(QStringLiteral("host"), m_metadata.host);
    tatoterm.insert(QStringLiteral("session"), m_metadata.sessionTitle);
    tatoterm.insert(QStringLiteral("protocol"), m_metadata.protocol);
    tatoterm.insert(QStringLiteral("appVersion"), m_metadata.appVersion);
    tatoterm.insert(QStringLiteral("startedAtMs"), QString::number(m_metadata.startedAtMs));

    QJsonObject env;
    env.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    env.insert(QStringLiteral("SHELL"), qEnvironmentVariable("SHELL"));

    QJsonObject header;
    header.insert(QStringLiteral("version"), 2);
    header.insert(QStringLiteral("width"), m_cols);
    header.insert(QStringLiteral("height"), m_rows);
    header.insert(QStringLiteral("timestamp"),
                  double(m_metadata.startedAtMs / 1000));
    header.insert(QStringLiteral("env"), env);
    header.insert(QStringLiteral("title"), m_metadata.sessionTitle);
    header.insert(QStringLiteral("tatoterm"), tatoterm);
    m_file.write(QJsonDocument(header).toJson(QJsonDocument::Compact) + "\n");
    m_file.write("[0.000, \"m\", \"recording started\"]\n");
    m_eventCount = 0;
    m_decoder = QStringDecoder(QStringDecoder::Utf8);
    m_elapsed.start();
    writeMeta(false);
    return true;
}

void SessionRecorder::record(const QByteArray &data)
{
    if (!isRecording() || data.isEmpty())
        return;
    const QString text = m_decoder.decode(data);
    if (text.isEmpty())
        return;
    const double time = double(m_elapsed.elapsed()) / 1000.0;
    QJsonArray event;
    event.append(time);
    event.append(QStringLiteral("o"));
    event.append(text);
    m_file.write(QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n");
    ++m_eventCount;
}

void SessionRecorder::stop()
{
    if (!isRecording())
        return;
    const double time = double(m_elapsed.elapsed()) / 1000.0;
    QJsonArray event;
    event.append(time);
    event.append(QStringLiteral("m"));
    event.append(QStringLiteral("recording stopped"));
    m_file.write(QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n");
    m_file.flush();
    m_file.close();
    writeMeta(true);
}

qint64 SessionRecorder::durationMs() const
{
    return m_elapsed.isValid() ? m_elapsed.elapsed() : 0;
}

void SessionRecorder::writeMeta(bool finished)
{
    if (m_filePath.isEmpty())
        return;
    const QString path = metaPath();
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("tatoterm-recording-v1"));
    root.insert(QStringLiteral("file"), QFileInfo(m_filePath).fileName());
    root.insert(QStringLiteral("session"), m_metadata.sessionTitle);
    root.insert(QStringLiteral("protocol"), m_metadata.protocol);
    root.insert(QStringLiteral("user"), m_metadata.user);
    root.insert(QStringLiteral("host"), m_metadata.host);
    root.insert(QStringLiteral("appVersion"), m_metadata.appVersion);
    root.insert(QStringLiteral("startedAtMs"), QString::number(m_metadata.startedAtMs));
    root.insert(QStringLiteral("durationMs"), QString::number(durationMs()));
    root.insert(QStringLiteral("cols"), m_cols);
    root.insert(QStringLiteral("rows"), m_rows);
    root.insert(QStringLiteral("events"), QString::number(m_eventCount));
    root.insert(QStringLiteral("finished"), finished);
    root.insert(QStringLiteral("endedAtMs"),
                QString::number(m_metadata.startedAtMs + durationMs()));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit())
        return;
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
}
