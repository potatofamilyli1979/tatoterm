#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include "knowledgebase/kbdocument.h"

class QFileSystemWatcher;

// 知识库的本地存储——每篇文档是一个 <id>.md(正文)+ <id>.json(元数据 sidecar)，
// 都平铺在同一个根目录下，图片附件另放 attachments/<docId>/ 子目录。跟
// ProfileStore 不是同一套机制(那边是 SQLite)，这里选文件+sidecar 是设计稿
// 明确要求的格式("文档存为本地 .md 文件，附一份 sidecar 记元数据")，用意是
// 文档本身脱离 app 也能被别的 markdown 工具直接打开。
//
// Phase 8c 接了真实同步——见下面"---- 账号同步(Phase 8c)专用 ----"这一段，
// 照抄 ProfileStore 的 *ChangedSince()/applyRemote*()/pendingTombstones()
// 那一套模式，只是这里没有数据库，改用一个小的本地墓碑文件(见
// removeDocument()/pendingTombstones() 的注释)。
class KbDocumentStore : public QObject
{
    Q_OBJECT

public:
    explicit KbDocumentStore(QObject *parent = nullptr);
    ~KbDocumentStore() override;

    // rootDir 留空时用 defaultRootDir()。会 mkpath 根目录和 attachments/ 子目录。
    bool open(const QString &rootDir = QString());

    QVector<KbDocument> listDocuments() const;

    // 分配新 id，落地一个空 .md + 一份 sidecar(createdAt=updatedAt=now)，
    // 返回新文档的 id。
    QString createDocument(const QString &title = QString());

    QString loadBody(const QString &id) const;
    // 写正文，顺带把 sidecar 的 updatedAt 打新——调用方不需要额外调
    // updateMetadata() 来更新时间戳。
    bool saveBody(const QString &id, const QString &markdown);

    // 重写 sidecar(标题/分类/标签/来源主机/共享范围)，updatedAt 打新。meta.id
    // 必须跟目标文档一致，其余字段(createdAt/syncedAt/serverId/summary/
    // sizeBytes/attachments)由这个方法自己管，调用方传的这几个字段会被忽略。
    bool updateMetadata(const QString &id, const KbDocument &meta);

    // 真删本地文件(.md/.json/attachments/<id>/ 整个目录)。如果这篇文档之前
    // 同步过(serverId 非空)，删之前先记一条墓碑(见 pendingTombstones())，
    // 好让 SyncClient 下次 push 的时候告诉服务端"这条要删"；从没同步过的
    // 文档直接删，不留墓碑(服务端压根不知道这篇文档存在过)。
    bool removeDocument(const QString &id);

    // 根目录路径——KbEditorView 拼"图片相对路径解析根目录"
    // (NormalTextEdit::setResourceBaseDir())、以及算 attachments 相对路径时要用。
    QString rootDir() const { return m_rootDir; }

    // 所有文档共享的 attachments 父目录(<root>/attachments)，不直接存图片，
    // 只是 attachmentsDirFor() 的父级——目前没有调用方需要这一层，留着是因为
    // open() 已经 mkpath 过这一级。
    QString attachmentsDir() const;

    // 单篇文档的附件目录(<root>/attachments/<docId>/)，对应服务端按文档分开
    // 存储的路径(kb/{owner_id}/{document_id}/{attachment_id}.{ext})。不在这里
    // mkpath——按需在真正保存图片的地方创建，避免每篇文档一打开就建空目录。
    QString attachmentsDirFor(const QString &docId) const;

    // ---- 账号同步(Phase 8c)专用，只有 core/syncclient.cpp 调这些 ----

    struct KbTombstone
    {
        QString id;
        qint64 deletedAt = 0;
    };

    // 自 sinceMs(epoch 毫秒，0=全量)起有改动(新建/编辑)的文档，不含已删除的
    // (那部分在 pendingTombstones() 里)。文件式存储没有索引，这里就是扫一遍
    // listDocuments() 再按 updatedAt 过滤——本地文档数量级不大，够用。
    QVector<KbDocument> documentsChangedSince(qint64 sinceMs) const;

    // removeDocument() 内部会在真正删文件之前自动记一条墓碑(仅当该文档
    // serverId 非空，即之前同步过)；这两个方法给 SyncClient 在 push 时
    // 读取/清理用，调用方不需要手动维护墓碑。落地成 <root>/.tombstones.json，
    // 一个存 {id, deletedAt} 的小 JSON 数组——KbDocumentStore 没有数据库，
    // 犯不着为了这么小一点状态另开一张表，一个 flat 文件足够。
    QVector<KbTombstone> pendingTombstones() const;
    void clearTombstones(const QStringList &ids);

    // pull 落地：按 id upsert 本地文档(id 就是服务端 UUID，见 kbdocument.h
    // 的类注释)；deleted=true 时本地硬删(若存在)。LWW：本地这篇如果比
    // remote.updatedAt 还新(或一样新)，直接跳过不覆盖，返回 false——调用方
    // (SyncClient)据此判断这条到底有没有真的被 pull 覆盖。body 是正文，跟
    // KbDocument 的其余元数据分开传(KbDocument 结构体本身不含正文，见
    // loadBody()/saveBody())。落地时会保留本地已知的附件同步状态
    // (KbDocument::attachments)，pull payload 里的文档条目不带这个字段。
    bool applyRemoteDocument(const KbDocument &remote, const QString &body, bool deleted);

    // push 成功后，把本地这篇文档标记为"已经同步到 remoteUpdatedAt 这个版本"
    // ——serverId 设成 id 本身(见 kbdocument.h 类注释)，syncedAt 设成
    // remoteUpdatedAt，其余字段不动。
    void markDocumentSynced(const QString &id, qint64 remoteUpdatedAt);

    // 一批远端改动已经落地完了——SyncClient 在 applyKbDocumentsPayload() 末尾调一次。
    // applyRemoteDocument() 不逐条 emit(一次 pull 可能上百篇)，改由调用方在整批
    // 结束后补发一次。
    // 本来目录的 QFileSystemWatcher 也会因为落盘而发出 documentsChanged()，但那是
    // “顺带”而不是保证(inotify 句柄有限、目录大时也会被合并/丢弃)，靠它的话另一台
    // 设备新建/改名的文档可能不出现(文档列表与左栏知识库角标都连的
    // documentsChanged())——所以远端落地这条路径自己补一次。
    void notifyRemoteChangesApplied();

    // ---- 附件同步状态，SyncClient 的知识库附件同步阶段用 ----

    // 这篇文档已知的附件同步状态(来自 sidecar 的 attachments 数组)。
    QVector<KbAttachmentRef> attachmentRefs(const QString &id) const;
    // 按 filename upsert 一条附件同步状态(上传/下载成功后调用)，不触碰文档
    // 正文/updatedAt——附件同步状态不参与文档本身的 LWW。
    void setAttachmentRef(const QString &id, const KbAttachmentRef &ref);
    // 扫 attachmentsDirFor(id) 目录，返回磁盘上实际存在的文件名列表——跟
    // attachmentRefs() 的已知状态一起用，找出"磁盘有文件但还没记录 serverId"
    // 的、需要上传的附件。
    QStringList attachmentFilesOnDisk(const QString &id) const;

signals:
    // 目录内容变化——跟 mdnote FileManager::folderContentsChanged 一样粗
    // 粒度，"有东西变了"，不细分具体是哪个文件、加的还是删的。
    void documentsChanged();

private:
    QString sidecarPath(const QString &id) const;
    QString bodyPath(const QString &id) const;
    QString tombstonesPath() const;
    bool writeSidecar(const KbDocument &doc) const;
    KbDocument readSidecar(const QString &id) const;
    bool sidecarExists(const QString &id) const;

    QString m_rootDir;
    QFileSystemWatcher *m_watcher = nullptr;
};
