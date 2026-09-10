#pragma once

#include <QHash>
#include <QWidget>

#include "ssh/sftpentry.h"

class SshWorker;
class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// SSH 会话里的远程文件面板，对应设计稿 design/TatoTerm_9a/ 的 "9a · SSH ·
// 远程文件管理" 一节。跟终端在同一个 tab 里左右分栏。
//
// **数据全部来自 SshWorker 的 SFTP 通道**——跟终端共用同一条 SSH 连接、同一个
// 工作线程，只认证一次。这条通道的身份跟你在终端里 sudo 出来的权限是两回事：
// 越权操作会按 SFTP 自己的身份失败并如实报错，这是设计上的明确取舍（见
// docs/ARCHITECTURE.md 第 9 节），不要试图绕过。
//
// 目录内容是**按需**拉的：展开一个节点才去列它，不预先递归。远程目录可能很大，
// 递归展开等于把整棵树拉下来。
class SftpPanel : public QWidget
{
    Q_OBJECT

public:
    explicit SftpPanel(SshWorker *worker, QWidget *parent = nullptr);

    // 打开并定位到某个目录（面包屑跟着走）。空路径表示家目录。
    void navigateTo(const QString &path);
    QString currentPath() const { return m_currentPath; }

signals:
    // 用户在树里选了"在终端中进入"。设计稿约定：树里双击目录只是打开它，
    // **不会**往终端敲 cd；要敲得显式用这个菜单项。
    void terminalCdRequested(const QString &path);

private slots:
    void handleSftpReady(int protocolVersion);
    void handleListed(const QString &requestedPath, const QString &resolvedPath,
                      const QVector<SftpEntry> &entries);
    void handleFailed(const QString &operation, const QString &message);

private:
    void buildUi();
    void rebuildBreadcrumb();
    void showContextMenu(const QPoint &pos);
    QTreeWidgetItem *itemForPath(const QString &path) const;
    static QString joinPath(const QString &base, const QString &name);

    SshWorker *m_worker = nullptr;
    QString m_currentPath;
    // 已经请求过、还在等结果的路径 -> 对应的树节点。展开是异步的：点开一个
    // 节点先发请求，结果回来才填内容，中间这段时间要认得住是谁在等。
    QHash<QString, QTreeWidgetItem *> m_pendingList;

    QWidget *m_breadcrumb = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QLabel *m_protocolLabel = nullptr;
    QToolButton *m_followButton = nullptr;
};
