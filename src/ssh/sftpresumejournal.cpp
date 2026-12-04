#include "ssh/sftpresumejournal.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace
{
constexpr qint64 kDayMs = 24 * 60 * 60 * 1000LL;

// 键 = 方向 + 两端路径。路径不做任何规范化，原样比较；调用方传绝对路径。
bool sameKey(const SftpResumeRecord &record, bool upload, const QString &localPath,
             const QString &remotePath)
{
    return record.upload == upload && record.localPath == localPath
           && record.remotePath == remotePath;
}

// 源的身份：大小必须完全相等；mtime 也必须相等。两边都是 0（都拿不到 mtime）
// 时算匹配，有些 SFTP 服务端就是不给 mtime，那种情况下只能信大小。但只有一边
// 是 0 就不算——说明源很可能已经换过一次了。
bool sameSource(const SftpResumeRecord &record, quint64 sourceSize, qint64 sourceMtimeSec)
{
    return record.sourceSize == sourceSize && record.sourceMtimeSec == sourceMtimeSec;
}

quint64 readU64(const QJsonObject &object, const QString &key)
{
    // 数字和字符串都接（手改过的账本可能把大数写成字符串）。
    return object.value(key).toVariant().toULongLong();
}

qint64 readI64(const QJsonObject &object, const QString &key)
{
    return object.value(key).toVariant().toLongLong();
}

// 坏数据一律当成"没有这条"：账本坏了只该让传输从头开始，不能抛也不能崩。
QVector<SftpResumeRecord> readFromDisk(const QString &filePath)
{
    QVector<SftpResumeRecord> records;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return records;

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return records;

    const QJsonArray array = document.object().value(QStringLiteral("records")).toArray();
    for (const QJsonValue &value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject object = value.toObject();
        SftpResumeRecord record;
        if (object.contains(QStringLiteral("upload")))
            record.upload = object.value(QStringLiteral("upload")).toBool();
        record.localPath = object.value(QStringLiteral("local")).toString();
        record.remotePath = object.value(QStringLiteral("remote")).toString();
        // 缺路径的记录匹配不上任何一次传输，当坏条跳过，别让它一直留在文件里。
        if (record.localPath.isEmpty() || record.remotePath.isEmpty())
            continue;
        record.sourceSize = readU64(object, QStringLiteral("sourceSize"));
        record.sourceMtimeSec = readI64(object, QStringLiteral("sourceMtime"));
        record.partialBytes = readU64(object, QStringLiteral("partial"));
        record.updatedAtMs = readI64(object, QStringLiteral("updatedAt"));
        records.append(record);
    }
    return records;
}

QJsonObject toJson(const SftpResumeRecord &record)
{
    QJsonObject object;
    object.insert(QStringLiteral("upload"), record.upload);
    object.insert(QStringLiteral("local"), record.localPath);
    object.insert(QStringLiteral("remote"), record.remotePath);
    // 文件大小和毫秒时间戳都在 double 的精确范围内（2^53），不转字符串。
    object.insert(QStringLiteral("sourceSize"), static_cast<double>(record.sourceSize));
    object.insert(QStringLiteral("sourceMtime"), static_cast<double>(record.sourceMtimeSec));
    object.insert(QStringLiteral("partial"), static_cast<double>(record.partialBytes));
    object.insert(QStringLiteral("updatedAt"), static_cast<double>(record.updatedAtMs));
    return object;
}

int indexOfKey(const QVector<SftpResumeRecord> &records, const SftpResumeRecord &probe)
{
    for (int i = 0; i < records.size(); ++i) {
        if (sameKey(records.at(i), probe.upload, probe.localPath, probe.remotePath))
            return i;
    }
    return -1;
}

void removeKey(QVector<SftpResumeRecord> *records, const SftpResumeRecord &probe)
{
    const int index = indexOfKey(*records, probe);
    if (index >= 0)
        records->removeAt(index);
}
} // namespace

SftpResumeJournal::SftpResumeJournal(const QString &filePath)
    : m_filePath(filePath.isEmpty() ? defaultFilePath() : filePath)
{
}

QString SftpResumeJournal::defaultFilePath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/.tatoterm");
    return dir + QStringLiteral("/sftp-resume.json");
}

bool SftpResumeJournal::resumable(bool upload, const QString &localPath,
                                  const QString &remotePath, quint64 sourceSize,
                                  qint64 sourceMtimeSec, quint64 targetSize,
                                  quint64 *offset) const
{
    // 每次都从磁盘重读，不用缓存：另一个 TatuTerm 进程可能刚记下/清掉一条。
    reload();
    for (const SftpResumeRecord &record : m_records) {
        if (!sameKey(record, upload, localPath, remotePath))
            continue;
        // 键对上了但源变了（size 或 mtime）就认账本那次中断已经作废，不能拿目标
        // 端那截当新源的前缀——这正是"只凭目标比源小就续传"会拼出怪物的场景。
        if (!sameSource(record, sourceSize, sourceMtimeSec))
            return false;
        // partialBytes 是上一次落账时记的；硬杀前最后几笔可能已经写出去了却没
        // 来得及记账，目标端会比它更大，那部分同样是合法前缀，所以取两者的大值。
        const quint64 written = std::max(record.partialBytes, targetSize);
        const quint64 at = std::min(written, sourceSize);
        // 目标端已经不小于源了：要么传完了，要么出过别的事，没有可续的字节。
        if (at >= sourceSize)
            return false;
        if (offset)
            *offset = at;
        return true;
    }
    return false;
}

void SftpResumeJournal::begin(bool upload, const QString &localPath,
                              const QString &remotePath, quint64 sourceSize,
                              qint64 sourceMtimeSec, quint64 partialBytes, qint64 nowMs)
{
    // 先读一遍再改：同键记录以这次为准，别键记录要原样留着。
    reload();
    SftpResumeRecord record;
    record.upload = upload;
    record.localPath = localPath;
    record.remotePath = remotePath;
    record.sourceSize = sourceSize;
    record.sourceMtimeSec = sourceMtimeSec;
    record.partialBytes = partialBytes;
    record.updatedAtMs = nowMs;

    const int index = indexOfKey(m_records, record);
    if (index >= 0)
        m_records[index] = record;
    else
        m_records.append(record);
    // 这个键这次是"活着"的，之前还没落盘的删除意图要撤销，否则 save() 会先把
    // 它剔掉再写回去（结果一样，但平白多一次磁盘读写）。
    removeKey(&m_removed, record);

    save();
}

void SftpResumeJournal::finish(bool upload, const QString &localPath, const QString &remotePath)
{
    reload();
    SftpResumeRecord probe;
    probe.upload = upload;
    probe.localPath = localPath;
    probe.remotePath = remotePath;
    if (indexOfKey(m_records, probe) < 0)
        return; // 本来就没记过，不用动文件

    removeKey(&m_records, probe);
    // 记下删除意图：save() 会先重读磁盘再合并，不记的话刚删的又被读回来了。
    m_removed.append(probe);
    save();
}

int SftpResumeJournal::prune(int maxAgeDays, qint64 nowMs)
{
    reload();
    const qint64 ageDays = maxAgeDays > 0 ? maxAgeDays : 0;
    const qint64 cutoff = nowMs - ageDays * kDayMs;

    QVector<SftpResumeRecord> kept;
    QVector<SftpResumeRecord> dropped;
    kept.reserve(m_records.size());
    for (const SftpResumeRecord &record : m_records) {
        // 严格早于 cutoff 才算过期；正好卡在边界上的保留。
        bool drop = record.updatedAtMs < cutoff;
        // download 的源在远端，本地判断不了，只按时间清；upload 的源就是本地文件，
        // 文件都没了这条记录只会挡住同名新文件（见类注释），顺手删掉。
        if (!drop && record.upload && !QFileInfo::exists(record.localPath))
            drop = true;
        if (drop)
            dropped.append(record);
        else
            kept.append(record);
    }

    if (dropped.isEmpty())
        return 0;

    m_records = kept;
    for (const SftpResumeRecord &record : dropped)
        m_removed.append(record);
    save();
    return dropped.size();
}

QVector<SftpResumeRecord> SftpResumeJournal::records() const
{
    reload(); // 同 resumable()：拿磁盘上最新的那份
    return m_records;
}

void SftpResumeJournal::ensureLoaded() const
{
    if (m_loaded)
        return;
    m_records = readFromDisk(m_filePath);
    // 还没落盘的删除也应用到这个视图上，否则 finish 之后 records() 还会看见它。
    for (const SftpResumeRecord &record : m_removed)
        removeKey(&m_records, record);
    m_loaded = true;
}

void SftpResumeJournal::reload() const
{
    m_loaded = false;
    ensureLoaded();
}

bool SftpResumeJournal::save() const
{
    // 写前重读磁盘再合并：另一个 TatuTerm 进程可能在这期间记了别的传输。不重读
    // 的话，我们手里这份旧快照一写回，对方的记录就没了。
    QVector<SftpResumeRecord> merged = readFromDisk(m_filePath);
    for (const SftpResumeRecord &record : m_removed)
        removeKey(&merged, record);
    for (const SftpResumeRecord &record : m_records) {
        const int index = indexOfKey(merged, record);
        if (index >= 0)
            merged[index] = record;
        else
            merged.append(record);
    }

    const QFileInfo info(m_filePath);
    const QString dir = info.absolutePath();
    if (!dir.isEmpty() && !QDir(dir).exists() && !QDir().mkpath(dir))
        return false;

    QJsonArray array;
    for (const SftpResumeRecord &record : merged)
        array.append(toJson(record));
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("records"), array);

    // QSaveFile 先写临时文件、commit 时才原子 rename：进程被硬杀也不会留下半个
    // JSON，最多是这次的记录没落账（下次传输从头来，不致命）。
    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    if (file.write(QJsonDocument(root).toJson(QJsonDocument::Compact)) < 0) {
        file.cancelWriting();
        return false;
    }
    if (!file.commit())
        return false;

    m_records = merged;
    m_removed.clear();
    m_loaded = true;
    return true;
}
