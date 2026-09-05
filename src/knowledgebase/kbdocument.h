#pragma once

#include <QString>
#include <QStringList>

// 知识库文档的元数据——本地一份 sidecar JSON 里存的就是这些字段
// (KbDocumentStore::updateMetadata()/loadMetadata())。仿 ConnectionProfile 的
// "同步友好"字段形状(serverId/updatedAt)，但这轮(Phase 8a)没有同步代码，
// serverId 恒为空、syncedAt 恒为 0——留着字段是为了 Phase 8b 落地时不用改
// 存储格式，不是这轮就要用。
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
    qint64 syncedAt = 0;  // 恒为 0(这轮没有同步)
    QString serverId;     // 恒为空(这轮没有同步)
    QString summary;      // 正文首个非空行，扫描时顺带缓存
    qint64 sizeBytes = 0;

    bool unsynced() const { return updatedAt > syncedAt; }
};
