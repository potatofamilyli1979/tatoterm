#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// 共享范围——Phase 9 共享功能新增字段，对应设计稿"文档共享"一节的三选一
// 单选("仅自己"/"团队共享"/"公开共享")。Phase 8c 接了真实同步之后，这几个
// 字段会原样传给服务端的 share_scope/shared_team/shared_editable。
enum class KbShareScope { Private, Team, Public };

QString kbShareScopeCode(KbShareScope scope);       // "private"/"team"/"public"，跟服务端字段值一致
KbShareScope kbShareScopeFromCode(const QString &code);

// 单个附件的本地同步状态——sidecar JSON 里 "attachments" 数组的一条。
// serverId 空 = 这个文件还没上传过；updatedAt 是服务端确认的 updated_at
// (毫秒)。附件是整份文件覆盖，没有"同一个文件名两端都改过"这种冲突场景，
// 这里不做 LWW，纯粹记录"上传/下载过没有"。
struct KbAttachmentRef
{
    QString filename;
    QString serverId;
    qint64 updatedAt = 0;
};

// 知识库文档的元数据——本地一份 sidecar JSON 里存的就是这些字段
// (KbDocumentStore::updateMetadata()/loadMetadata())。仿 ConnectionProfile 的
// "同步友好"字段形状(serverId/updatedAt)。
//
// Phase 8c 同步落地时的一个关键简化：KbDocumentStore::createDocument() 早就
// 用 QUuid::createUuid() 当本地 id(见那个方法)，服务端 KbDocument 主键也是
// 客户端可写的 UUID(见 server/knowledgebase/serializers.py 的注释)——两边
// 天然是同一个值，不需要像 ConnectionProfile 那样维护"本地自增 id -> 服务端
// UUID"的映射表。于是这里的 serverId 字段被重新解读为一个更简单的东西："这个
// id 有没有成功推送过服务端"(空=从没推过)，而不是"一个不同的远端标识"——
// KbDocumentStore::markDocumentSynced() 把它设成 id 本身。这个语义变化只影响
// 这一个字段怎么用，不影响它的存储格式(还是一个 QString)。
struct KbDocument
{
    // 稳定身份，构造时分配一次(QUuid)，文件名 <id>.md / <id>.json 都用它，
    // 不用标题——改标题只是改 sidecar 字段，不涉及文件改名，也就不需要
    // mdnote 那套"重命名追踪"信号链路。
    QString id;
    QString title;
    // "排障笔记/k8s" 这种斜杠分隔的字符串，不是真实子目录——分类树在
    // KbCategoryPanel 里按字符串切分现算，参见 grouppanel.cpp 的父子聚合
    // 算法，这里是同一套技法换了数据源。
    QString categoryPath;
    QStringList tags;
    // 未来终端右键"保存到知识库"要用的来源主机名，这轮永远是空。
    QString sourceHost;
    qint64 createdAt = 0; // 毫秒
    qint64 updatedAt = 0;
    qint64 syncedAt = 0;  // 上一次成功同步(pull 落地或 push 被 applied)时的 updated_at；0=从没同步过
    QString serverId;     // 见上面的类注释——非空即"这个 id 已经上过服务端"，空则是"从没同步过"
    QString summary;      // 正文首个非空行，扫描时顺带缓存
    qint64 sizeBytes = 0;

    // Phase 9 共享——shareScope 恒为 Private 除非用户在 ShareDialog 里主动改；
    // sharedTeamId 只在 Team 范围下有意义，sharedEditable 同理("只读"/"可编辑"
    // 二选一，公开共享强制只读，不读这个字段)。
    KbShareScope shareScope = KbShareScope::Private;
    QString sharedTeamId;
    bool sharedEditable = false;

    // 这篇文档已知的附件同步状态——KbDocumentStore::attachmentRefs()/
    // setAttachmentRef() 维护，SyncClient 的知识库附件同步阶段读写。跟正文/
    // 其它元数据一样存在 sidecar 里(见 writeSidecar()/readSidecar())。
    QVector<KbAttachmentRef> attachments;

    bool unsynced() const { return updatedAt > syncedAt; }
};
