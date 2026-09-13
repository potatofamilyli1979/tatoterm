#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QString>
#include <QStringList>
#include <QThread>

#include <atomic>

#include <libssh/callbacks.h>

#include "core/proxyconfig.h"
#include "ssh/sftpentry.h"

struct ssh_session_struct;
struct ssh_channel_struct;
struct sftp_session_struct;
struct sftp_file_struct;

// SSH 连接的工作线程。libssh 的 API 是阻塞式的（连接、认证、channel 读写都
// 会阻塞），所以整条连接跑在自己的线程里，跟 GUI 线程只通过信号槽和一个小
// 互斥区交换数据——跟 VncWorker(vnc/vncworker.h) 是同一个范式，那边
// libvncclient 也是阻塞 API，这里照搬它的结构，包括"输入事件先攒进队列、由
// 工作线程在自己的循环里取走"这一点。
//
// **为什么换成 libssh。** 原来是 spawn 系统 `ssh` 命令接到本地 pty 上。那条
// 路走不通两件事：
//   1. SFTP 面板需要一条能发 SFTP 子系统请求的通道，而手上只有终端字节流。
//      复用已认证连接的标准办法是 OpenSSH 的 ControlMaster，但 Win32-OpenSSH
//      不实现它（PowerShell/Win32-OpenSSH#1328，2019 年至今挂在 backlog），
//      跟这个项目的 Windows 目标直接冲突。
//   2. Windows 上还得指望系统装了 ssh.exe。
// 改用 libssh 之后，终端和 SFTP 是同一条连接上的两个 channel，只认证一次，
// 全平台行为一致，也不再依赖外部命令。当初决定"不引入 libssh"时担心要自己
// 实现的那些，libssh 都有现成 API：ssh_options_parse_config()(~/.ssh/config)、
// SSH_OPTIONS_PROXYJUMP(跳板机)、ssh_session_is_known_server()(主机指纹)、
// ssh_userauth_agent()、ssh_userauth_kbdint()(2FA)。
class SshWorker : public QThread
{
    Q_OBJECT

public:
    struct ConnectParams
    {
        QString host;
        quint16 port = 22;
        QString username;
        QString privateKeyPath; // 空 = 不显式指定，走 agent 和默认 key
        // 这条 profile 保存过的密码。空 = 不做密码认证。
        // 跟原来 sshpass 那条路不一样：libssh 直接把密码传给协议栈，不需要
        // 借一个外部程序去应答另一个进程的终端提示。
        QString password;
        QString jumpHost; // 空 = 不走跳板机；格式 [user@]host[:port]
        // 跳板机自己的凭据。**必须单独给**——libssh 的 ProxyJump 会为跳板机
        // 另开一个 session，那个 session 不继承主 session 的 identity/password，
        // 不给凭据的话它只能靠 agent 和 ~/.ssh 里的默认 key；两者都没有时连接
        // 直接被重置（实测过：报 "Socket error: 连接被对方重置"，看起来像网络
        // 问题，其实是跳板机认证失败）。
        QString jumpPrivateKeyPath;
        QString jumpPassword;
        // 代理（SOCKS5 / HTTP CONNECT）。与跳板机**二选一**，两个都填时以
        // 代理为准并记一条日志，见 doConnect()。
        ProxyConfig proxy;
        // 代理密码的明文，由调用方从系统密钥链取出来传进来（ProxyConfig
        // 里只有 credentialRef，不存密码）；代理不要求认证时为空。
        QString proxyPassword;
        // 登录后先执行的命令，执行完 exec 一个登录 shell 接手（跟原来
        // `ssh -t "cmd; exec $SHELL -l"` 的语义一致，见 sshsession.cpp 里
        // 那段注释解释为什么必须再 exec 一个 shell）。
        QString loginCommand;
        int cols = 80;
        int rows = 24;
    };

    // 主机指纹的判定结果。对应 libssh 的 ssh_known_hosts_e，翻译成我们自己的
    // 枚举，免得上层跟着 include libssh 的头。
    enum class HostKeyStatus { Ok, Unknown, Changed, Other, Error };

    explicit SshWorker(ConnectParams params, QObject *parent = nullptr);
    ~SshWorker() override;

    // 下面几个都是线程安全的，GUI 线程直接调。
    void requestStop();
    void sendData(const QByteArray &data);
    void resizePty(int cols, int rows);
    // 主机指纹确认的回应——GUI 线程弹完对话框之后调这个把工作线程放行。
    // accepted=false 表示用户拒绝，连接中止。
    void answerHostKey(bool accepted, bool remember);

    // ── SFTP ────────────────────────────────────────────────────────────
    //
    // **跟终端共用同一条 SSH 连接、同一个工作线程。** libssh 的 session 不是
    // 线程安全的，SFTP 不能另开线程去碰同一个 session；而另开一条连接又要再
    // 认证一次（这正是当初放弃"spawn ssh + 单开 libssh"那个方案的原因）。
    // 所以请求排进队列，由 pumpLoop() 在自己的循环里顺带处理。
    //
    // SFTP 通道是**按需**建立的：面板默认关着，第一次真正用到时才
    // sftp_new()+sftp_init()。设计稿里那个开关默认就是关的。
    //
    // 这条通道的身份跟终端里 sudo 出来的权限是两回事——越权操作会按 SFTP
    // 自己的身份失败，如实报错，见 docs/ARCHITECTURE.md 第 9 节。
    void requestSftpList(const QString &path);

    // ── 文件操作 ──
    //
    // 全部是**异步**的：调用只是把任务排进队列，做完了发 sftpOperationDone()
    // 或 sftpFailed()。没有一个"等它做完"的同步版本，故意的——SFTP 的每一次
    // 往返都是网络往返，同步 API 在 GUI 线程上等于卡界面。
    //
    // 递归操作（删目录、下载目录、上传目录）**不在一次调用里递归完**，而是
    // "处理一层 → 把子项展开成更多任务塞回队列"，每轮 pump 只做一层。这样删
    // 一个几万文件的目录也不会把终端卡住，而且中途能取消。
    void requestSftpMkdir(const QString &path);
    void requestSftpCreateFile(const QString &path);
    void requestSftpRename(const QString &from, const QString &to);
    // isDir 决定走 rmdir 还是 unlink；目录会递归删干净。**不可逆，调用方
    // 负责先做二次确认。**
    void requestSftpRemove(const QString &path, bool isDir);
    void requestSftpUpload(const QString &localPath, const QString &remoteDir, bool isDir);
    void requestSftpDownload(const QString &remotePath, const QString &localDir, bool isDir);
    // 取消整个传输队列，包括正在传的那一笔。已经写出去的部分保留在目标端
    // ——SFTP 没有事务，假装"已回滚"是撒谎；界面上如实说"已取消"。
    void cancelSftpTransfers();

signals:
    // **接这些信号时必须传上下文对象**：
    //   connect(worker, &SshWorker::dataReceived, this, [this](QByteArray d){ ... });
    //                                             ^^^^ 不能省
    // 省掉的话 Qt 用的是"在发射线程里直接调"的语义，lambda 会跑在这个工作
    // 线程上——那里没有事件循环（QTimer 永远不触发），而且直接碰 GUI 对象
    // 是未定义行为。写测试时踩过一次：省了上下文对象，回调里的
    // QTimer::singleShot 一声不响地不执行，查了半天。
    void connected();
    void disconnected();
    void errorOccurred(QString message);
    void dataReceived(QByteArray data);
    // 主机指纹需要用户确认（首次连接，或者指纹变了）。工作线程会阻塞等
    // answerHostKey()——不能自作主张接受，指纹变化可能是中间人。
    void hostKeyConfirmationNeeded(SshWorker::HostKeyStatus status, QString fingerprint);

    // SFTP 通道就绪（第一次用到时才建）。带上服务端协议版本，设计稿的面板
    // 底栏要显示 "SFTP v3" 这一格。
    void sftpReady(int protocolVersion);
    // requestedPath 是调用方当初传进来的原样字符串（面板拿它对上自己那笔挂起
    // 的请求），resolvedPath 是服务端规范化之后的绝对路径。两个都给：面板用
    // "." 表示家目录发请求，但面包屑、"复制路径"、子项路径拼接都必须是绝对
    // 路径，否则用户复制出去的是 "./foo" 这种拿到别处没法用的东西。
    void sftpListed(QString requestedPath, QString resolvedPath, QVector<SftpEntry> entries);
    // operation 是出错的操作名（"list"/"download"…），给界面拼提示用。
    void sftpFailed(QString operation, QString message);
    // 一笔非传输类操作做完了（mkdir/rename/remove/新建文件）。path 是受影响
    // 的**目录**，面板拿它决定刷新哪一层。
    void sftpOperationDone(QString operation, QString path);
    // 传输进度。name 是当前这个文件的名字，queueRemaining 是队列里还剩多少
    // 笔（展开中的递归任务也算），设计稿状态栏那一段就靠这几个字段拼。
    // bytesPerSecond 是这一笔从开始到现在的平均速度，不是瞬时值——瞬时值在
    // 状态栏上跳得没法读。
    void sftpTransferProgress(bool upload, QString name, quint64 done, quint64 total, double bytesPerSecond,
                              int queueRemaining);
    // 整个队列跑完（或被取消）。ok=false 时 message 说明原因。
    void sftpTransferFinished(bool ok, QString message);

protected:
    void run() override;

private:
    bool doConnect(QString *error);
    // 经代理拨一条到 m_params.host 的连接，把 fd 交给 libssh（SSH_OPTIONS_FD）。
    // 只在配了代理时调，见 doConnect()。
    bool dialProxyConnection(QString *error);
    bool verifyHostKey(QString *error);
    bool authenticate(QString *error);
    bool openShell(QString *error);
    void pumpLoop();
    // 一笔 SFTP 任务。见上面 requestSftpRemove() 那段关于"递归 = 队列展开"
    // 的说明。
    struct SftpTask
    {
        enum class Type {
            List,        // 列目录，结果发 sftpListed()
            Mkdir,       // 建远端目录（已存在不算错——展开上传目录时会重复建）
            CreateFile,  // 建空的远端文件
            Rename,      // path -> other
            Unlink,      // 删远端文件
            Rmdir,       // 删空的远端目录
            RemoveTree,  // 递归删：展开成子项的 RemoveTree/Unlink + 自己的 Rmdir
            Upload,      // 本地文件 path -> 远端文件 other
            UploadTree,  // 本地目录 path -> 远端目录 other，展开
            Download,    // 远端文件 path -> 本地文件 other
            DownloadTree // 远端目录 path -> 本地目录 other，展开
        };
        Type type = Type::List;
        QString path;
        QString other;
    };

    // 处理排队的 SFTP 请求。只在工作线程里调。
    void drainSftpRequests();
    // 做一笔非传输任务；传输任务交给 startTransfer()/advanceTransfer()。
    void runTask(const SftpTask &task);
    bool readRemoteDir(const QString &path, QVector<SftpEntry> *entries, QString *resolved,
                       const QString &operation);
    void expandRemoveTree(const QString &path);
    void expandDownloadTree(const QString &remoteDir, const QString &localDir);
    void expandUploadTree(const QString &localDir, const QString &remoteDir);
    bool startTransfer(const SftpTask &task);
    // 推进正在传的那一笔，最多花 kTransferBudgetMs。返回 false 表示这一笔
    // 已经结束（成功、失败或被取消）。
    bool advanceTransfer();
    void finishTransfer(bool ok, const QString &message);
    // 终结整批传输：清掉队列里剩下的传输任务，发 sftpTransferFinished(false)。
    void abortTransferBatch(const QString &message);
    // 清掉队列里还没开始的传输任务，返回有没有真的清掉东西。
    bool purgeTransferTasks();
    void enqueueFront(const QVector<SftpTask> &tasks);
    int queueSize();
    bool ensureSftp();
    // libssh 的跳板机回调（C 函数指针，userdata 传 this）。见 doConnect()
    // 里注册处的注释。
    static int jumpAuthenticate(ssh_session_struct *session, void *userdata);
    static int jumpVerifyKnownHost(ssh_session_struct *session, void *userdata);
    void closeSession();

    ConnectParams m_params;
    ssh_session_struct *m_session = nullptr;
    ssh_channel_struct *m_channel = nullptr;
    // 跳板机回调结构体。libssh 只存指针不拷贝，所以必须活到连接结束，
    // 不能是 doConnect() 里的局部变量。
    ssh_jump_callbacks_struct m_jumpCallbacks{};
    sftp_session_struct *m_sftp = nullptr;

    QMutex m_sftpMutex;
    QList<SftpTask> m_sftpTasks;
    std::atomic<bool> m_cancelTransfers{false};

    // 正在传的那一笔。传输是**分块**的：每轮 pump 只搬 kTransferBudgetMs
    // 那么久，剩下的下一轮接着搬——整块搬完再回来的话，终端在传大文件期间
    // 就是死的。
    struct ActiveTransfer
    {
        bool upload = false;
        QString name;
        QString remotePath;
        QString localPath;
        sftp_file_struct *remote = nullptr;
        QFile *local = nullptr;
        quint64 done = 0;
        quint64 total = 0;
        QElapsedTimer clock;
        qint64 lastReportMs = -1;
    };
    ActiveTransfer m_transfer;
    bool m_transferActive = false;
    // 队列里出现过传输任务（用来决定跑完之后发不发 sftpTransferFinished）。
    bool m_transferBatch = false;
    std::atomic<bool> m_stopRequested{false};

    // 待发给对端的字节。用队列而不是直接写 channel：channel 只能在工作线程
    // 里碰，libssh 的 session 不是线程安全的。
    QMutex m_outMutex;
    QByteArray m_pendingOut;
    // 待应用的窗口尺寸，只保留最新一次——用户拖窗口时会连着来一堆，中间那些
    // 没有意义。跟 VncWorker 对鼠标位置事件的处理是同一个道理。
    std::atomic<bool> m_resizePending{false};
    std::atomic<int> m_pendingCols{0};
    std::atomic<int> m_pendingRows{0};

    // 主机指纹确认的握手：工作线程置 waiting 之后自旋等 GUI 线程写 answered。
    std::atomic<bool> m_hostKeyAnswered{false};
    std::atomic<bool> m_hostKeyAccepted{false};
    std::atomic<bool> m_hostKeyRemember{false};
};
