#include "knowledgebase/kbdocumentstore.h"

#include <QDateTime>
#include <QSet>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>
#include <QUuid>

namespace
{
qint64 nowEpochMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

// 正文前 512 字节里第一个非空行，掐掉常见的 markdown 标记符——跟 mdnote
// FileManager::extractSummary() 同样的启发式，不存进 sidecar，扫描时现算。
QString extractSummary(const QString &body)
{
    const QString head = body.left(512);
    for (const QString &lineRaw : head.split(QLatin1Char('\n'))) {
        QString line = lineRaw.trimmed();
        while (!line.isEmpty() &&
               (line.front() == QLatin1Char('#') || line.front() == QLatin1Char('-') ||
                line.front() == QLatin1Char('>') || line.front() == QLatin1Char('*')))
            line = line.mid(1).trimmed();
        if (!line.isEmpty())
            return line;
    }
    return QString();
}
} // namespace

KbDocumentStore::KbDocumentStore(QObject *parent) : QObject(parent) {}

KbDocumentStore::~KbDocumentStore() = default;

bool KbDocumentStore::open(const QString &rootDir)
{
    QString dir = rootDir;
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (dir.isEmpty())
            dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + QStringLiteral("/.tatoterm");
        dir += QStringLiteral("/knowledgebase");
    }
    if (!QDir().mkpath(dir))
        return false;
    if (!QDir().mkpath(dir + QStringLiteral("/attachments")))
        return false;
    m_rootDir = dir;

    delete m_watcher;
    m_watcher = new QFileSystemWatcher(this);
    m_watcher->addPath(m_rootDir);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &KbDocumentStore::documentsChanged);
    return true;
}

QString KbDocumentStore::sidecarPath(const QString &id) const
{
    return m_rootDir + QLatin1Char('/') + id + QStringLiteral(".json");
}

QString KbDocumentStore::bodyPath(const QString &id) const
{
    return m_rootDir + QLatin1Char('/') + id + QStringLiteral(".md");
}

QString KbDocumentStore::tombstonesPath() const
{
    return m_rootDir + QStringLiteral("/.tombstones.json");
}

QString KbDocumentStore::attachmentsDir() const
{
    return m_rootDir + QStringLiteral("/attachments");
}

QString KbDocumentStore::attachmentsDirFor(const QString &docId) const
{
    return attachmentsDir() + QLatin1Char('/') + docId;
}

bool KbDocumentStore::sidecarExists(const QString &id) const
{
    return QFile::exists(sidecarPath(id));
}

bool KbDocumentStore::writeSidecar(const KbDocument &doc) const
{
    QJsonObject o;
    o[QStringLiteral("id")] = doc.id;
    o[QStringLiteral("title")] = doc.title;
    o[QStringLiteral("categoryPath")] = doc.categoryPath;
    o[QStringLiteral("tags")] = QJsonArray::fromStringList(doc.tags);
    o[QStringLiteral("sourceHost")] = doc.sourceHost;
    o[QStringLiteral("createdAt")] = doc.createdAt;
    o[QStringLiteral("updatedAt")] = doc.updatedAt;
    o[QStringLiteral("syncedAt")] = doc.syncedAt;
    o[QStringLiteral("serverId")] = doc.serverId;
    o[QStringLiteral("shareScope")] = static_cast<int>(doc.shareScope);
    o[QStringLiteral("sharedTeamId")] = doc.sharedTeamId;
    o[QStringLiteral("sharedEditable")] = doc.sharedEditable;

    // 附件同步状态(Phase 8c)——每条 {filename, serverId, updatedAt}，见
    // kbdocument.h 的 KbAttachmentRef 注释。
    QJsonArray attachmentsJson;
    for (const KbAttachmentRef &ref : doc.attachments) {
        QJsonObject a;
        a[QStringLiteral("filename")] = ref.filename;
        a[QStringLiteral("serverId")] = ref.serverId;
        a[QStringLiteral("updatedAt")] = ref.updatedAt;
        attachmentsJson.append(a);
    }
    o[QStringLiteral("attachments")] = attachmentsJson;

    QFile f(sidecarPath(doc.id));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return true;
}

KbDocument KbDocumentStore::readSidecar(const QString &id) const
{
    KbDocument doc;
    doc.id = id;

    QFile f(sidecarPath(id));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        doc.title = o.value(QStringLiteral("title")).toString();
        doc.categoryPath = o.value(QStringLiteral("categoryPath")).toString();
        for (const QJsonValue &v : o.value(QStringLiteral("tags")).toArray())
            doc.tags << v.toString();
        doc.sourceHost = o.value(QStringLiteral("sourceHost")).toString();
        doc.createdAt = o.value(QStringLiteral("createdAt")).toVariant().toLongLong();
        doc.updatedAt = o.value(QStringLiteral("updatedAt")).toVariant().toLongLong();
        doc.syncedAt = o.value(QStringLiteral("syncedAt")).toVariant().toLongLong();
        doc.serverId = o.value(QStringLiteral("serverId")).toString();
        // 三个字段是 Phase 9 才加的——旧 sidecar(Phase 8a/8b 时代写的)没有这几个
        // key，value() 对不存在的 key 返回空 QJsonValue，toInt()/toString()/
        // toBool() 都能安全兜底成 0/空/false，不需要额外的"字段存在性"判断。
        doc.shareScope = static_cast<KbShareScope>(o.value(QStringLiteral("shareScope")).toInt());
        doc.sharedTeamId = o.value(QStringLiteral("sharedTeamId")).toString();
        doc.sharedEditable = o.value(QStringLiteral("sharedEditable")).toBool();

        // attachments 是 Phase 8c 才加的字段，同样的"不存在就是空数组"兜底。
        for (const QJsonValue &v : o.value(QStringLiteral("attachments")).toArray()) {
            const QJsonObject a = v.toObject();
            KbAttachmentRef ref;
            ref.filename = a.value(QStringLiteral("filename")).toString();
            ref.serverId = a.value(QStringLiteral("serverId")).toString();
            ref.updatedAt = a.value(QStringLiteral("updatedAt")).toVariant().toLongLong();
            doc.attachments << ref;
        }
    }

    QFile body(bodyPath(id));
    if (body.open(QIODevice::ReadOnly)) {
        doc.sizeBytes = body.size();
        QTextStream stream(&body);
        stream.setEncoding(QStringConverter::Utf8);
        doc.summary = extractSummary(stream.read(512));
    }
    return doc;
}

QVector<KbDocument> KbDocumentStore::listDocuments() const
{
    QVector<KbDocument> docs;
    if (m_rootDir.isEmpty())
        return docs;
    const QDir dir(m_rootDir);
    for (const QFileInfo &info : dir.entryInfoList(QStringList() << QStringLiteral("*.json"), QDir::Files))
        docs << readSidecar(info.completeBaseName());
    return docs;
}

QString KbDocumentStore::createDocument(const QString &title)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    KbDocument doc;
    doc.id = id;
    doc.title = title;
    doc.createdAt = doc.updatedAt = nowEpochMs();
    writeSidecar(doc);

    QFile body(bodyPath(id));
    if (body.open(QIODevice::WriteOnly | QIODevice::Truncate))
        body.close();
    return id;
}

QString KbDocumentStore::loadBody(const QString &id) const
{
    QFile f(bodyPath(id));
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    QTextStream stream(&f);
    stream.setEncoding(QStringConverter::Utf8);
    return stream.readAll();
}

bool KbDocumentStore::saveBody(const QString &id, const QString &markdown)
{
    // 内容跟盘上那份一模一样就什么都不做。**尤其是不能刷新 updatedAt**：调用方
    // (KbEditorView::save())有好几条"顺手保存一下"的路径(切换文档、标题框失焦、
    // Ctrl+S 连按)，内容没变还打新时间的话，文档会无缘无故跳到"按修改时间"列表
    // 最前面，也会被同步当成有改动重新上传一遍。
    if (loadBody(id) == markdown && sidecarExists(id))
        return true;

    QFile f(bodyPath(id));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QTextStream stream(&f);
    stream.setEncoding(QStringConverter::Utf8);
    stream << markdown;
    stream.flush();

    KbDocument doc = readSidecar(id);
    doc.updatedAt = nowEpochMs();
    return writeSidecar(doc);
}

bool KbDocumentStore::updateMetadata(const QString &id, const KbDocument &meta)
{
    KbDocument doc = readSidecar(id);
    // 同 saveBody()：这几个字段一个都没变就别写，免得平白刷新 updatedAt。
    if (doc.title == meta.title && doc.categoryPath == meta.categoryPath && doc.tags == meta.tags
        && doc.sourceHost == meta.sourceHost && doc.shareScope == meta.shareScope
        && doc.sharedTeamId == meta.sharedTeamId && doc.sharedEditable == meta.sharedEditable)
        return true;

    doc.title = meta.title;
    doc.categoryPath = meta.categoryPath;
    doc.tags = meta.tags;
    doc.sourceHost = meta.sourceHost;
    doc.shareScope = meta.shareScope;
    doc.sharedTeamId = meta.sharedTeamId;
    doc.sharedEditable = meta.sharedEditable;
    doc.updatedAt = nowEpochMs();
    return writeSidecar(doc);
}

bool KbDocumentStore::removeDocument(const QString &id)
{
    // 只在这篇文档之前同步过(serverId 非空)的时候留墓碑——从没同步过的文档
    // 服务端根本不知道它存在，删了不用告诉任何人。完全照抄
    // ProfileStore::recordTombstoneIfSynced() 的判断逻辑，只是落地成文件而
    // 不是数据库行。必须在真的删文件之前读 sidecar，删完就读不到了。
    if (sidecarExists(id)) {
        const KbDocument doc = readSidecar(id);
        if (!doc.serverId.isEmpty()) {
            QJsonArray tombstones;
            QFile f(tombstonesPath());
            if (f.open(QIODevice::ReadOnly)) {
                tombstones = QJsonDocument::fromJson(f.readAll()).array();
                f.close();
            }
            QJsonObject t;
            t[QStringLiteral("id")] = id;
            t[QStringLiteral("deletedAt")] = nowEpochMs();
            tombstones.append(t);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                f.write(QJsonDocument(tombstones).toJson(QJsonDocument::Compact));
                f.close();
            }
        }
    }

    // 文件本来就不存在也算删干净：删除是幂等的。之前这里直接 QFile::remove()
    // 的返回值，sidecar 或 .md 任意一个已经不在（同步/上一次删除只删掉一半、
    // 手工清理过）就会弹"文件没能删干净，请检查磁盘权限"——但盘上其实已经没
    // 东西了，权限也没问题，提示完全误导。只有删完仍然存在才算失败。
    const auto removeIfExists = [](const QString &path) {
        return !QFile::exists(path) || QFile::remove(path);
    };
    const bool a = removeIfExists(sidecarPath(id));
    const bool b = removeIfExists(bodyPath(id));
    QDir(attachmentsDirFor(id)).removeRecursively(); // 附件目录一起清掉，缺失时静默忽略
    if (!a || !b) {
        qWarning() << "[kb] 删除文档残留文件:" << sidecarPath(id) << bodyPath(id)
                   << "sidecarExists=" << QFile::exists(sidecarPath(id))
                   << "bodyExists=" << QFile::exists(bodyPath(id));
    }
    return a && b;
}

// ============================================================
// 账号同步(Phase 8c)——core/syncclient.cpp 专用，见 kbdocumentstore.h 的注释
// ============================================================

QVector<KbDocument> KbDocumentStore::documentsChangedSince(qint64 sinceMs) const
{
    // 已经打了墓碑的 id 不能再当"有改动"推上去：删除之后如果同一轮同步先
    // pull 回了云端版本，文档会被重新落盘，于是同一批 push 里既推它又推
    // 墓碑，服务端按 updated_at 判冲突，删除永远赢不了——实测就是这个症状：
    // 删一篇已同步的文档，弹冲突框，选保留云端/保留本地都删不掉。
    QSet<QString> deleted;
    for (const KbTombstone &t : pendingTombstones())
        deleted.insert(t.id);

    // unsynced() 那一条见头文件里的说明：光看 updatedAt > sinceMs 会让"没被
    // 服务端确认过、时间戳又已经落在水位线之下"的文档永远推不上去。
    QVector<KbDocument> result;
    for (const KbDocument &doc : listDocuments()) {
        if (deleted.contains(doc.id))
            continue;
        if (doc.updatedAt > sinceMs || doc.unsynced())
            result << doc;
    }
    return result;
}

qint64 KbDocumentStore::pendingTombstoneTime(const QString &id) const
{
    QFile f(tombstonesPath());
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == id)
            return o.value(QStringLiteral("deletedAt")).toVariant().toLongLong();
    }
    return -1;
}

void KbDocumentStore::bumpTombstone(const QString &id, qint64 atLeastMs)
{
    QFile f(tombstonesPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    f.close();
    bool changed = false;
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject o = arr.at(i).toObject();
        if (o.value(QStringLiteral("id")).toString() != id)
            continue;
        const qint64 current = o.value(QStringLiteral("deletedAt")).toVariant().toLongLong();
        if (current < atLeastMs) {
            o[QStringLiteral("deletedAt")] = atLeastMs;
            arr.replace(i, o);
            changed = true;
        }
    }
    if (!changed)
        return;
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        f.close();
    }
}

QVector<KbDocumentStore::KbTombstone> KbDocumentStore::pendingTombstones() const
{
    QVector<KbTombstone> result;
    QFile f(tombstonesPath());
    if (!f.open(QIODevice::ReadOnly))
        return result;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        KbTombstone t;
        t.id = o.value(QStringLiteral("id")).toString();
        t.deletedAt = o.value(QStringLiteral("deletedAt")).toVariant().toLongLong();
        result << t;
    }
    return result;
}

void KbDocumentStore::clearTombstones(const QStringList &ids)
{
    if (ids.isEmpty())
        return;
    QFile f(tombstonesPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    f.close();

    QJsonArray kept;
    for (const QJsonValue &v : arr) {
        if (!ids.contains(v.toObject().value(QStringLiteral("id")).toString()))
            kept.append(v);
    }
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
        f.close();
    }
}

bool KbDocumentStore::applyRemoteDocument(const KbDocument &remote, const QString &body, bool deleted)
{
    // 本地已经明确删过这篇、而且删除还没被服务端确认：云端版本**不能**把它
    // 复活。否则删除会被下一次 pull 撤销，用户看到的就是"删了又回来"。
    // 如果云端版本比本地删除时间还新（别的设备在删除之后又改过），把墓碑
    // 顶到它之后，让下一轮 push 里的删除赢——删除确认框里已经写明"其他
    // 设备上的同一篇也会被删除"，这里按用户的删除意图执行。
    if (!deleted) {
        const qint64 tombstoneTime = pendingTombstoneTime(remote.id);
        if (tombstoneTime >= 0) {
            if (remote.updatedAt >= tombstoneTime)
                bumpTombstone(remote.id, remote.updatedAt + 1000);
            return false;
        }
    }

    const bool localExists = sidecarExists(remote.id);
    if (localExists) {
        const KbDocument local = readSidecar(remote.id);
        if (local.updatedAt >= remote.updatedAt)
            return false; // 本地更新(或一样新)，这条留给本轮同步的 push 阶段去覆盖服务端
    }

    if (deleted) {
        if (localExists) {
            QFile::remove(sidecarPath(remote.id));
            QFile::remove(bodyPath(remote.id));
            QDir(attachmentsDirFor(remote.id)).removeRecursively();
        }
        // 远端已经确认删除了，本地要是还留着一条同一 id 的待推送墓碑，也一并
        // 清掉——不然下次 push 会白白再推一次一个服务端早就处理过的删除。
        clearTombstones({remote.id});
        return true;
    }

    KbDocument doc = remote;
    // 附件同步状态是本地状态，pull 回来的文档 payload 不带这个字段(附件走
    // 独立的 attachments 数组，见 KbPullView)——保留本地已知的，不要被一个
    // 默认构造的空 KbDocument 覆盖掉。
    if (localExists)
        doc.attachments = readSidecar(remote.id).attachments;
    doc.serverId = remote.id; // 已确认存在于服务端
    doc.syncedAt = remote.updatedAt;

    QFile f(bodyPath(remote.id));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream stream(&f);
        stream.setEncoding(QStringConverter::Utf8);
        stream << body;
    }
    writeSidecar(doc);
    return true;
}

void KbDocumentStore::notifyRemoteChangesApplied()
{
    // 一批远端文档已经落地完了——见头文件里的说明，applyRemoteDocument()
    // 有意不逐条发信号，统一在这里补一次。
    emit documentsChanged();
}

void KbDocumentStore::markDocumentSynced(const QString &id, qint64 remoteUpdatedAt)
{
    if (!sidecarExists(id))
        return;
    KbDocument doc = readSidecar(id);
    doc.serverId = id;
    doc.syncedAt = remoteUpdatedAt;
    writeSidecar(doc);
}

QVector<KbAttachmentRef> KbDocumentStore::attachmentRefs(const QString &id) const
{
    return readSidecar(id).attachments;
}

void KbDocumentStore::setAttachmentRef(const QString &id, const KbAttachmentRef &ref)
{
    if (!sidecarExists(id))
        return;
    KbDocument doc = readSidecar(id);
    bool found = false;
    for (KbAttachmentRef &existing : doc.attachments) {
        if (existing.filename == ref.filename) {
            existing = ref;
            found = true;
            break;
        }
    }
    if (!found)
        doc.attachments << ref;
    writeSidecar(doc);
}

QStringList KbDocumentStore::attachmentFilesOnDisk(const QString &id) const
{
    QStringList result;
    const QDir dir(attachmentsDirFor(id));
    if (!dir.exists())
        return result;
    for (const QFileInfo &info : dir.entryInfoList(QDir::Files))
        result << info.fileName();
    return result;
}
