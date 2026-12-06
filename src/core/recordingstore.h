#pragma once

#include <QString>
#include <QVector>

// 一条录制（.cast + .cast.meta.json）。列表页/审计导出只读这两个文件，
// 不依赖数据库。
struct RecordingEntry
{
    QString filePath;
    QString metaPath;
    QString session;
    QString protocol;
    QString user;
    QString host;
    qint64 startedAtMs = 0;
    qint64 endedAtMs = 0;
    qint64 durationMs = 0;
    qint64 sizeBytes = 0;
    bool finished = false;
};

class RecordingStore
{
public:
    // AppDataLocation/recordings。
    static QString defaultDirectory();

    // 按开始时间倒序。损坏/读不出 header 的文件跳过，不让一条坏录像
    // 把整个列表弄崩；error 只在目录本身不可读时设置。
    static QVector<RecordingEntry> list(const QString &directory, QString *error = nullptr);

    // 把 cast + meta 复制到 targetDir；成功返回 true。
    static bool exportEntry(const RecordingEntry &entry, const QString &targetDir, QString *error = nullptr);
    // 导出成一份可读的审计 JSON（header + metadata + 事件数组）。
    static bool exportAuditJson(const RecordingEntry &entry, const QString &targetFile, QString *error = nullptr);
    static bool remove(const RecordingEntry &entry, QString *error = nullptr);
};
