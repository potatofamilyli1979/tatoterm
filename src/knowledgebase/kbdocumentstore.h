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

    // 这个 id 有没有"还没被服务端确认"的删除墓碑；返回墓碑时间，没有返回 -1。
    // pull 落地时用它挡住"刚删掉的文档被云端版本复活"。
    qint64 pendingTombstoneTime(const QString &id) const;
    // 把墓碑时间顶到 atLeastMs（云端版本的 updated_at 比本地删除时间还新时，
    // 用更晚的时间让下一轮 push 里的删除赢）。
    void bumpTombstone(const QString &id, qint64 atLeastMs);

    // 待推送的文档：自 sinceMs(epoch 毫秒，0=全量)起有改动的，**加上所有本地
    // 还没被服务端确认过的**(updatedAt > syncedAt)。**已经打了墓碑的 id 一律
    // 排除**——删除之后如果同一轮同步先 pull 回了云端版本，再把它当"有改动"
    // 推上去，会变成"同一批里既推文档又推墓碑"，服务端按 updated_at 判冲突，
    // 删除永远赢不了（实测：删一篇已同步的文档，弹冲突框、选什么都删不掉）。
    // 不含已删除的(那部分在 pendingTombstones() 里)。文件式存储没有索引，这里就是扫一遍
    // listDocuments() 再过滤——本地文档数量级不大，够用。
    //
    // 为什么不能只按 updatedAt > sinceMs 选：水位线(sync/kbLastSyncedAt)取自
    // 服务端的 server_time，而 updatedAt 是本地时钟。只要有一轮 push 没被服务端
    // 采纳(推送被拒、账号不对、时钟偏差、中途断网)，那篇文档的 updatedAt 就落在
    // 已经前进的水位线之下，之后**永远**选不中——pull 用的也是同一个 since，
    // 于是两边都绕开它，界面上就一直显示"待同步"、手动同步也没反应。实测遇到过
    // 四篇：换过登录账号后它们属于旧账号，服务端每轮都 rejected，水位线照样前进。
    // 加上 unsynced() 这一条之后，只要本地还没被确认，每轮都会重试。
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
