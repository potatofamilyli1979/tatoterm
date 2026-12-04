#pragma once

#include <QHash>
#include <QSet>
#include <QVector>
#include <QWidget>

#include "ssh/sftpentry.h"
#include "ssh/sftptransfer.h"

class SshWorker;
class QFileSystemWatcher;
class QLabel;
class QResizeEvent;
class QTemporaryDir;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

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
    ~SftpPanel() override;

    // 打开并定位到某个目录（面包屑跟着走）。空路径表示家目录。
    void navigateTo(const QString &path);
    QString currentPath() const { return m_currentPath; }

    // 终端上报的当前工作目录（来自 TermWidget::workingDirectoryChanged，即
    // OSC 7 / OSC 3008）。**不解析用户敲的 cd**——设计稿明确要求这一点，
    // 那样 pushd、脚本里的切换、符号链接全都对不上。
    //
    // 远端 shell 不上报时这个方法永远不会被调用，「跟随 cd」按钮就一直是禁用
    // 状态并说明原因——假装在跟随比没有这个功能更糟。
    void setTerminalWorkingDirectory(const QString &path);
    QString terminalWorkingDirectory() const { return m_terminalCwd; }
    bool followAvailable() const { return m_followAvailable; }
    bool followEnabled() const;
    bool followDetached() const { return m_detached; }
    // 远程文件本地编辑：下载一份临时副本，用系统默认程序打开，保存后自动
    // 回传（右键菜单「编辑…」）。openWithSystemHandler=false 只准备副本、
    // 不真的启动外部程序——自动化测试走完整的"保存→回传"链路时用，免得
    // 在测试机上弹一个编辑器。
    void editRemoteFile(const QString &remotePath, bool openWithSystemHandler = true);
    // 当前被高亮成"终端所在目录"的那个节点的路径，空表示没有高亮（终端所在
    // 目录就是面板根、或者根本不在眼前这棵树里）。给自动化测试断言用。
    QString highlightedPath() const;

signals:
    // 用户在树里选了"在终端中进入"。设计稿约定：树里双击目录只是打开它，
    // **不会**往终端敲 cd；要敲得显式用这个菜单项。
    void terminalCdRequested(const QString &path);
    // 用户同意往远端 shell 注入上报设置（见 ssh/shellintegration.h）。面板
    // 自己不碰连接，由 SshSession 去发。
    void shellIntegrationRequested();

private slots:
    void handleSftpReady(int protocolVersion);
    // 一笔非传输操作做完了（新建/重命名/删除/上传收尾）——刷新受影响的那一层。
    void handleOperationDone(const QString &operation, const QString &path);
    void handleListed(const QString &requestedPath, const QString &resolvedPath,
                      const QVector<SftpEntry> &entries);
    void handleFailed(const QString &operation, const QString &message);
    void handleTransferQueue(const SftpTransferQueue &queue);
    void handleTransferProgress(bool upload, const QString &name, quint64 done, quint64 total,
                                double bytesPerSecond, int queueRemaining, int itemId);
    void handleTransferCompleted(bool ok, bool upload, const QString &remotePath,
                                 const QString &localPath, const QString &tag,
                                 const QString &message, qint64 remoteMtimeSec);
    void handleEditedFileChanged(const QString &localPath);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    // 第一次真正被显示出来的时候才去列目录 —— SFTP 通道是按需建立的，面板
    // 没打开就不该碰远端。
    void showEvent(QShowEvent *event) override;
    // 拖拽高亮层要跟着面板尺寸走（它是子 widget，不参与布局）。
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildUi();
    // userInitiated 决定"跟随"要不要转成已偏离状态：用户自己点去别处会挂起
    // 跟随，程序自己发起的（刷新、跟随过去）不会。
    void navigateTo(const QString &path, bool userInitiated);
    // 回到终端所在目录并恢复跟随。
    void syncToTerminalCwd();
    // 把 m_terminalCwd 对应的节点高亮出来（只挪高亮和滚动位置，**不折叠**
    // 用户已经展开的其他节点——设计稿明确要求）。
    void highlightTerminalCwd();
    void updateFollowButton();
    void promptShellIntegration();
    void rebuildBreadcrumb();
    void showContextMenu(const QPoint &pos);
    // 重新列某一层。path 是那一层的路径；它在树里没有对应节点（比如就是当前
    // 根目录）时刷新整个根。
    void refreshPath(const QString &path);
    // 右键菜单那几组动作。分出来是因为菜单本身已经够长了，塞进 lambda 会让
    // showContextMenu() 变成一屏看不完的东西。
    void promptCreate(const QString &dirPath, bool folder);
    void promptRename(const QString &path);
    void promptDelete(const QString &path, bool isDir);
    void promptUpload(const QString &dirPath, bool folder);
    void promptDownload(const QString &path, bool isDir);
    void queueEditSave(const QString &localPath);
    QTreeWidgetItem *itemForPath(const QString &path) const;
    static QString joinPath(const QString &base, const QString &name);
    // 传输队列（面板下半部分那一条）。worker 发完整快照，这里只负责画。
    void buildTransferQueueUi(QVBoxLayout *root);
    // 拖拽上传的高亮层（设计稿 #SftpDropOverlay）。
    void buildDropOverlay();
    // 光标下面这一行对应的落点目录：目录就是它自己，文件是它所在的目录，
    // 空白处是面板当前目录。
    QString dropTargetDirAt(const QPoint &pos) const;
    void updateDropOverlay(const QString &dir);
    void hideDropOverlay();
    void rebuildQueueRows();
    void updateQueueTitle();
    void clearQueueRows();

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
    QWidget *m_dropOverlay = nullptr;
    QLabel *m_dropHint = nullptr;
    QString m_dropTargetDir;
    QWidget *m_queue = nullptr;
    QLabel *m_queueTitle = nullptr;
    QToolButton *m_queueCancel = nullptr;
    QTreeWidget *m_queueTree = nullptr;
    QTimer *m_queueHideTimer = nullptr;
    QVector<SftpTransferItem> m_queueItems;
    QHash<int, QTreeWidgetItem *> m_queueRows;
    // 这一批的真实计数。items 可能被截断（见 SftpTransferQueue 注释）。
    int m_queueRemaining = 0;
    int m_queueDone = 0;
    int m_queueFailed = 0;

    // 一个远端文件在本地编辑中的状态。key 是本地临时路径（每个远端文件只有
    // 一个，见 editRemoteFile()）。
    struct EditEntry
    {
        QString remotePath;
        QString localPath;
        // 远端 mtime 的检查基准，取"下载副本时"或"上次回传成功后"的值。
        qint64 expectedMtimeSec = 0;
        bool saving = false;
        // 回传还没结束文件又变了：等这一笔完成后再传一次，不要并发覆盖。
        bool dirty = false;
        bool openWithSystemHandler = true;
    };
    QHash<QString, EditEntry> m_edits;
    QTemporaryDir *m_editDir = nullptr;
    int m_editSerial = 0;
    QFileSystemWatcher *m_editWatcher = nullptr;
    QTimer *m_editDebounce = nullptr;
    QSet<QString> m_editPending;

    QString m_terminalCwd;
    // 收到过至少一次上报才算"这台机器支持跟随"。没收到过就别让用户去点一个
    // 点了也没用的开关。
    bool m_followAvailable = false;
    // 已偏离：跟随开着，但用户手动点去了别的目录。设计稿要求这时候按钮转半开
    // 并显示「已偏离」，点一下回到终端所在目录并恢复。
    bool m_detached = false;
    // 眼下这次列目录是不是用户自己发起的——决定列完之后要不要转成已偏离。
    bool m_pendingUserNav = false;
    QTreeWidgetItem *m_highlighted = nullptr;
    // 面板有没有被真正打开过。没打开过之前，连"跟随 cd"收到的上报也只记下来
    // 不去列目录：列一次就把 SFTP 通道建起来了，而设计上那条通道要按需建。
    bool m_everShown = false;
};
