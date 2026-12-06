#include "core/recordingstore.h"

#include <QCoreApplication>

#include <algorithm>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace
{
QString errorText(const QString &action, const QString &path, const QString &detail = QString())
{
    return QCoreApplication::translate("RecordingStore", "%1失败：%2%3")
        .arg(action, path, detail.isEmpty() ? QString() : QStringLiteral("（%2）").arg(detail));
}

qint64 toLongLong(const QJsonValue &value)
{
    if (value.isDouble())
        return qint64(value.toDouble());
    return value.toString().toLongLong();
}
} // namespace

QString RecordingStore::defaultDirectory()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share/tatoterm");
    return base + QStringLiteral("/recordings");
}

QVector<RecordingEntry> RecordingStore::list(const QString &directory, QString *error)
{
    if (error != nullptr)
        error->clear();
    QVector<RecordingEntry> entries;
    QDir dir(directory);
    if (!dir.exists())
        return entries;
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.cast")}, QDir::Files, QDir::Time);
    for (const QFileInfo &info : files) {
        QFile cast(info.absoluteFilePath());
        if (!cast.open(QIODevice::ReadOnly))
            continue;
        const QByteArray firstLine = cast.readLine();
        cast.close();
        QJsonParseError parseError;
        const QJsonDocument headerDoc = QJsonDocument::fromJson(firstLine, &parseError);
        if (parseError.error != QJsonParseError::NoError || !headerDoc.isObject())
            continue;

        RecordingEntry entry;
        entry.filePath = info.absoluteFilePath();
        entry.metaPath = entry.filePath + QStringLiteral(".meta.json");
        entry.sizeBytes = info.size();
        const QJsonObject header = headerDoc.object();
        entry.session = header.value(QStringLiteral("title")).toString();
        entry.startedAtMs = qint64(header.value(QStringLiteral("timestamp")).toDouble() * 1000.0);
        const QJsonObject tatoterm = header.value(QStringLiteral("tatoterm")).toObject();
        if (entry.session.isEmpty())
            entry.session = tatoterm.value(QStringLiteral("session")).toString();
        entry.user = tatoterm.value(QStringLiteral("user")).toString();
        entry.host = tatoterm.value(QStringLiteral("host")).toString();
        entry.protocol = tatoterm.value(QStringLiteral("protocol")).toString();

        QFile meta(entry.metaPath);
        if (meta.open(QIODevice::ReadOnly)) {
            const QJsonDocument metaDoc = QJsonDocument::fromJson(meta.readAll());
            meta.close();
            if (metaDoc.isObject()) {
                const QJsonObject object = metaDoc.object();
                entry.session = object.value(QStringLiteral("session")).toString(entry.session);
                entry.protocol = object.value(QStringLiteral("protocol")).toString(entry.protocol);
                entry.user = object.value(QStringLiteral("user")).toString(entry.user);
                entry.host = object.value(QStringLiteral("host")).toString(entry.host);
                entry.startedAtMs = toLongLong(object.value(QStringLiteral("startedAtMs")));
                entry.durationMs = toLongLong(object.value(QStringLiteral("durationMs")));
                entry.endedAtMs = toLongLong(object.value(QStringLiteral("endedAtMs")));
                entry.finished = object.value(QStringLiteral("finished")).toBool();
            }
        }
        if (entry.startedAtMs == 0)
            entry.startedAtMs = info.lastModified().toMSecsSinceEpoch();
        if (entry.endedAtMs == 0)
            entry.endedAtMs = entry.startedAtMs + entry.durationMs;
        if (entry.session.isEmpty())
            entry.session = info.completeBaseName();
        entries.append(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const RecordingEntry &a, const RecordingEntry &b) {
        return a.startedAtMs > b.startedAtMs;
    });
    return entries;
}

bool RecordingStore::exportEntry(const RecordingEntry &entry, const QString &targetDir, QString *error)
{
    if (error != nullptr)
        error->clear();
    QDir dir(targetDir);
    if (!dir.exists() && !QDir().mkpath(targetDir)) {
        if (error != nullptr)
            *error = errorText(QCoreApplication::translate("RecordingStore", "创建导出目录"), targetDir);
        return false;
    }
    const QString target = dir.filePath(QFileInfo(entry.filePath).fileName());
    if (QFile::exists(target))
        QFile::remove(target);
    if (!QFile::copy(entry.filePath, target)) {
        if (error != nullptr)
            *error = errorText(QCoreApplication::translate("RecordingStore", "复制录制文件"), entry.filePath);
        return false;
    }
    if (QFile::exists(entry.metaPath)) {
        const QString metaTarget = target + QStringLiteral(".meta.json");
        if (QFile::exists(metaTarget))
            QFile::remove(metaTarget);
        QFile::copy(entry.metaPath, metaTarget); // 旁车文件复制失败不阻塞主文件
    }
    return true;
}

bool RecordingStore::exportAuditJson(const RecordingEntry &entry, const QString &targetFile, QString *error)
{
    if (error != nullptr)
        error->clear();
    QFile cast(entry.filePath);
    if (!cast.open(QIODevice::ReadOnly)) {
        if (error != nullptr)
            *error = errorText(QCoreApplication::translate("RecordingStore", "读取录制文件"), entry.filePath);
        return false;
    }
    const QByteArray firstLine = cast.readLine();
    const QJsonDocument headerDoc = QJsonDocument::fromJson(firstLine);
    if (!headerDoc.isObject()) {
        if (error != nullptr)
            *error = QCoreApplication::translate("RecordingStore", "录制文件 header 损坏：%1").arg(entry.filePath);
        return false;
    }
    QJsonArray events;
    while (!cast.atEnd()) {
        const QByteArray line = cast.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QJsonDocument eventDoc = QJsonDocument::fromJson(line);
        if (eventDoc.isArray())
            events.append(eventDoc.array());
    }
    cast.close();

    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("tatoterm-audit-v1"));
    root.insert(QStringLiteral("exportedAtMs"), QString::number(QDateTime::currentMSecsSinceEpoch()));
    root.insert(QStringLiteral("file"), QFileInfo(entry.filePath).fileName());
    root.insert(QStringLiteral("session"), entry.session);
    root.insert(QStringLiteral("protocol"), entry.protocol);
    root.insert(QStringLiteral("user"), entry.user);
    root.insert(QStringLiteral("host"), entry.host);
    root.insert(QStringLiteral("startedAtMs"), QString::number(entry.startedAtMs));
    root.insert(QStringLiteral("endedAtMs"), QString::number(entry.endedAtMs));
    root.insert(QStringLiteral("durationMs"), QString::number(entry.durationMs));
    root.insert(QStringLiteral("header"), headerDoc.object());
    root.insert(QStringLiteral("events"), events);

    QSaveFile file(targetFile);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr)
            *error = errorText(QCoreApplication::translate("RecordingStore", "写入审计文件"), targetFile);
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error != nullptr)
            *error = errorText(QCoreApplication::translate("RecordingStore", "提交审计文件"), targetFile,
                               file.errorString());
        return false;
    }
    QFile::setPermissions(targetFile, QFile::ReadOwner | QFile::WriteOwner);
    return true;
}

bool RecordingStore::remove(const RecordingEntry &entry, QString *error)
{
    if (error != nullptr)
        error->clear();
    bool ok = true;
    if (QFile::exists(entry.filePath) && !QFile::remove(entry.filePath))
        ok = false;
    if (QFile::exists(entry.metaPath) && !QFile::remove(entry.metaPath))
        ok = false;
    if (!ok && error != nullptr)
        *error = QCoreApplication::translate("RecordingStore", "删除录制文件失败：%1").arg(entry.filePath);
    return ok;
}
