#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include "knowledgebase/kbdocument.h"

class QFileSystemWatcher;

// 知识库的本地存储——每篇文档是一个 <id>.md(正文)+ <id>.json(元数据 sidecar)，
// 都平铺在同一个根目录下，图片附件另放 attachments/ 子目录。跟 ProfileStore
// 不是同一套机制(那边是 SQLite)，这里选文件+sidecar 是设计稿明确要求的
// 格式("文档存为本地 .md 文件，附一份 sidecar 记元数据")，用意是文档本身
// 脱离 app 也能被别的 markdown 工具直接打开。
//
// 这轮(Phase 8a)没有同步——removeDocument() 直接删文件，不记墓碑；墓碑表
// 留给 Phase 8b 真正接同步协议时再加，到时候这个类要跟着改。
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

    // 重写 sidecar(标题/分类/标签/来源主机)，updatedAt 打新。meta.id 必须
    // 跟目标文档一致，其余字段(createdAt/syncedAt/serverId/summary/sizeBytes)
    // 由这个方法自己管，调用方传的这几个字段会被忽略。
    bool updateMetadata(const QString &id, const KbDocument &meta);

    bool removeDocument(const QString &id);

    QString attachmentsDir() const;

signals:
    // 目录内容变化——跟 mdnote FileManager::folderContentsChanged 一样粗
    // 粒度，"有东西变了"，不细分具体是哪个文件、加的还是删的。
    void documentsChanged();

private:
    QString sidecarPath(const QString &id) const;
    QString bodyPath(const QString &id) const;
    bool writeSidecar(const KbDocument &doc) const;
    KbDocument readSidecar(const QString &id) const;

    QString m_rootDir;
    QFileSystemWatcher *m_watcher = nullptr;
};
