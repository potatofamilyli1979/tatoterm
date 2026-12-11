#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QVector>

#include <atomic>

#include <libssh/callbacks.h>

#include "core/hostfacts.h"
#include "core/proxyconfig.h"
#include "ssh/sftpentry.h"
#include "ssh/sftpresumejournal.h"
#include "ssh/sftptransfer.h"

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
        // known_hosts 的路径。空 = libssh 默认（~/.ssh/known_hosts）。测试和
        // 便携场景可以指到别处，避免把测试主机的指纹写进用户自己的文件。
        QString knownHostsPath;
        QString keyPassphrase;  // 加密私钥的口令，从系统密钥链取；空 = 没保存过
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
        // 非空 = **一次性命令模式**：连上、认证之后 exec 这条命令，收完
        // stdout/stderr 和退出码就断开；不开 shell、不做系统探测/监控/SFTP。
        // 多主机批量执行用它，不为了跑一条命令给每台机器开一个完整会话 tab。
        QString execCommand;
        // 批量执行：主机指纹未知/变化时**不弹窗**，直接失败并提示先用普通
        // 连接确认。批量场景下每台机器弹一个"是否信任"对话框没法用。
        bool rejectUnknownHostKey = false;
        // 只对交互式 SSH 会话启用：通过 ssh_channel_request_auth_agent()
        // 让远端可以借本机 ssh-agent 的密钥签名。批量/部署/探测默认 false。
        bool forwardAgent = false;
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
    // 键盘交互认证（TOTP/2FA 服务器通常走这里）的回应。answers 必须与
    // keyboardInteractivePrompt 的 prompts 一一对应；accepted=false 表示用户
    // 取消。工作线程会阻塞等待这个调用。
    void answerKeyboardInteractive(bool accepted, const QStringList &answers);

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
    // tag 是调用方自己的记号，原样回在 sftpTransferCompleted() 里。目前用于
    // 远程文件编辑：同一批传输里既有"打开编辑前的下载"又有"保存后的回传"，
    // 界面要靠 tag 认得出哪一笔是自己的。
    void requestSftpUpload(const QString &localPath, const QString &remoteDir, bool isDir,
                           const QString &tag = QString());
    void requestSftpDownload(const QString &remotePath, const QString &localDir, bool isDir,
                             const QString &tag = QString());
    // 下载到**精确的本地路径**（远程编辑用：临时文件名由界面决定，不能按
    // 远端 basename 放到某个目录里）。
    void requestSftpDownloadTo(const QString &remotePath, const QString &localPath,
                               const QString &tag = QString());
    // 本地编辑后回传：写到精确的远端路径，并且 expectedRemoteMtimeSec > 0
    // 时先核对远端 mtime——编辑期间远端被另一个人改过就拒绝覆盖，不拿旧内容
    // 盖掉别人的修改。0 = 不检查（普通上传走普通路径，不会用这个）。
    void requestSftpUploadEdit(const QString &localPath, const QString &remotePath,
                               qint64 expectedRemoteMtimeSec, const QString &tag = QString());
    // 取消整个传输队列，包括正在传的那一笔。已经写出去的部分保留在目标端
    // ——SFTP 没有事务，假装"已回滚"是撒谎；界面上如实说"已取消"。
    void cancelSftpTransfers();
    // 清掉面板上已经结束的那批记录（队列里还有东西时它们照样在传）。
    // 面板那个队列条上的 × 就是它。
    void clearSftpTransferHistory();
    // 请求重发一次队列快照。面板中途打开时用：之前的快照它没收到。
    void refreshSftpTransferQueue() { m_queueDirty = true; }

    // ── 端口转发（本地 / 远程 / 动态 SOCKS）────────────────────────────
    //
    // 三种转发都开在**这条已认证连接**上（跟终端、SFTP 共用同一个 session），
    // 不重新登录、不需要目标机装任何东西。生命周期跟这条连接绑定：tab 一关，
    // 工作线程退出，所有通道和远端监听一起消失——这个工具不做后台常驻隧道。
    //
    // 线程边界跟 SFTP 一样：下面几个方法在 GUI 线程调用，只把请求排进队列，
    // 真正的 libssh 调用全在 pumpLoop() 里做，结果通过信号回 GUI 线程。
    // 返回的 id 由原子计数器分配（远程转发的对端连接是在 worker 线程里
    // 出现的，id 也在那里分配）。
    int openTunnel(const QString &destHost, quint16 destPort);
    void sendTunnelData(int tunnelId, const QByteArray &data);
    void closeTunnel(int tunnelId);
    int requestRemoteForward(const QString &bindAddress, quint16 bindPort);
    void cancelRemoteForward(int forwardId);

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
    // 目标系统的探测结果——连上之后异步发一次（不阻塞终端）。探测失败就
    // 不会发，调用方不要等它，也不要把"没收到"当成连接问题。
    void hostFactsDetected(HostFacts facts);
    // 主机指纹需要用户确认（首次连接，或者指纹变了）。工作线程会阻塞等
    // answerHostKey()——不能自作主张接受，指纹变化可能是中间人。
    void hostKeyConfirmationNeeded(SshWorker::HostKeyStatus status, QString newFingerprint,
                                   QString oldFingerprint, QString host, quint16 port);
    // 键盘交互认证提示。服务器要求 TOTP/短信验证码时，name/instruction 和
    // prompts 是服务器给的文案；echoFlags[i] 非 0 表示该输入可以明文显示，
    // 0 表示应按密码框（不回显）处理。
    void keyboardInteractivePrompt(QString name, QString instruction, QStringList prompts,
                                   QVector<int> echoFlags);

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
    // 队列快照。**每次队列结构变化才发**（新任务、开始、结束、取消），不是
    // 每 120ms 一次——进度请接下面的 sftpTransferProgress()。
    void sftpTransferQueue(SftpTransferQueue queue);
    // 传输进度。name 是当前这个文件的名字，queueRemaining 是队列里还剩多少
    // 笔（展开中的递归任务也算），设计稿状态栏那一段就靠这几个字段拼。
    // bytesPerSecond 是这一笔从开始到现在的平均速度，不是瞬时值——瞬时值在
    // 状态栏上跳得没法读。itemId 用来在面板的队列里认出是哪一行。
    void sftpTransferProgress(bool upload, QString name, quint64 done, quint64 total, double bytesPerSecond,
                              int queueRemaining, int itemId);
    // 一笔传输结束（成功或失败）。tag 是调用方当初给的原样记号；下载时
    // remoteMtimeSec 是远端文件的 mtime，上传且做了并发检查时是回传后远端
    // 的新 mtime（其余情况为 0）。编辑回传要靠它更新下一次检查的基准。
    void sftpTransferCompleted(bool ok, bool upload, QString remotePath, QString localPath, QString tag,
                               QString message, qint64 remoteMtimeSec);
    // 整个队列跑完（或被取消）。ok=false 时 message 说明原因。
    void sftpTransferFinished(bool ok, QString message);

    // ── 端口转发 ──
    void tunnelOpened(int tunnelId);
    void tunnelOpenFailed(int tunnelId, QString message);
    void tunnelData(int tunnelId, QByteArray data);
    void tunnelClosed(int tunnelId);
    // 远端监听请求的结果。boundPort 可能跟请求的端口不同（请求 0 = 让服务端挑）。
    void remoteForwardReady(int forwardId, quint16 boundPort);
    void remoteForwardFailed(int forwardId, QString message);
    // 对端连到了远端监听端口：worker 已经建好通道，GUI 那边去连本机目标再把
    // 两边接起来。
    void remoteForwardIncoming(int forwardId, int tunnelId);

    // 会话内监控（无 agent）——采样脚本每 ~2 秒吐一个数据块，这里已经按
    // 起止标记切好块；解析与百分比计算在 core/monitorstats.cpp。
    void monitorSample(QString block);

    // 一次性命令模式（execCommand 非空）结束。ok=false 时 error 说明原因
    // （连接/认证/exec 失败、取消）；exitCode 是远端 shell 的退出码，
    // 拿不到时 -1。输出按 UTF-8 解码，超过上限会截断并置 truncated。
    void commandFinished(bool ok, int exitCode, QString stdoutText, QString stderrText, QString error,
                         bool truncated, qint64 durationMs);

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
    // execCommand 模式：开一条 exec 通道、收输出、等退出码。只在工作线程里跑。
    bool runExecCommand();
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
        // 传输任务才用：队列显示用的 id、调用方的记号、上传源文件大小
        // （入队时取一次，快照就不用每个都去 stat 本地文件了）、编辑回传的
        // 远端 mtime 检查基准。
        int itemId = 0;
        QString tag;
        quint64 sizeHint = 0;
        qint64 expectedRemoteMtimeSec = 0;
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
    void finishTransfer(bool ok, const QString &message, bool cancelled = false);
    // 终结整批传输：清掉队列里剩下的传输任务，发 sftpTransferFinished(false)。
    void abortTransferBatch(const QString &message);
    // 把队列里还没开始的传输任务摘出来（不包含普通文件操作）。调用方
    // （abortTransferBatch）负责把它们记成「已取消」，界面上要如实显示这一批
    // 里有多少笔没传。
    QVector<SftpTask> takeQueuedTransferTasks();
    bool hasQueuedTransferTasks();
    static bool isTransferTask(const SftpTask &task);
    // 发一次队列快照。**只能在 worker 线程里调**（它会读 m_sftpTasks 和
    // 正在传的那一笔）。
    // force=true 跳过节流：整批结束时必须把最终状态发出去，否则界面可能停在
    // "传输中"直到下一次有别的动作。
    void emitTransferQueue(bool force = false);
    void appendFinishedTransfer(const SftpTransferItem &item);
    // 远端文件的 size/mtime。不存在或 stat 失败返回 false。
    bool statRemoteFile(const QString &path, quint64 *size, qint64 *mtimeSec);
    void enqueueFront(const QVector<SftpTask> &tasks);
    int queueSize();
    bool ensureSftp();
    // libssh 的跳板机回调（C 函数指针，userdata 传 this）。见 doConnect()
    // 里注册处的注释。
    static int jumpAuthenticate(ssh_session_struct *session, void *userdata);
    static int jumpVerifyKnownHost(ssh_session_struct *session, void *userdata);
    // 目标系统探测——一条独立 exec 通道，连上之后才开始，**不阻塞终端**：
    // 每轮 pump 只读一次非阻塞，超过 5 秒或读满 8KB 就收尾。见 .cpp 里的
    // 脚本和注释。
    void startHostFactsProbe();
    void pumpHostFactsProbe();
    void finishHostFactsProbe();
    void startMonitor();
    void pumpMonitor();
    void stopMonitor();
    // 端口转发——请求队列的处理、通道的读写与远端监听的接受，都只在这个
    // 工作线程里跑。
    void drainTunnelRequests();
    void pumpTunnels();
    void closeTunnelChannel(int tunnelId);
    void closeAllTunnels();
    // Agent 转发：注册 libssh 回调、桥接 auth-agent channel 与本机
    // SSH_AUTH_SOCK。只有交互式 SshSession 会打开这个开关。
    bool setupAgentForwarding(QString *error);
    void pumpAgentForwarding();
    void closeAgentChannels();
    static ssh_channel handleAgentChannel(ssh_session session, void *userdata);
    void closeSession();

    ConnectParams m_params;
    ssh_session_struct *m_session = nullptr;
    // 服务器打开 auth-agent channel 时由 libssh 回调；每个 channel 对应
    // 本机 ssh-agent 的一个独立 socket。
    ssh_callbacks_struct m_agentCallbacks{};
    struct AgentChannel
    {
        ssh_channel channel = nullptr;
        int agentFd = -1;
        QByteArray toAgent;
        QByteArray toRemote;
        bool agentClosed = false;
    };
    // 用指针数组：libssh 在 pumpAgentForwarding() 读 channel 时可能回调
    // handleAgentChannel() 并追加新通道；如果直接存对象，QVector 扩容会让
    // 正在使用的引用失效。
    QVector<AgentChannel *> m_agentChannels;
    ssh_channel_struct *m_channel = nullptr;
    ssh_channel_struct *m_probeChannel = nullptr;
    QByteArray m_probeOutput;
    qint64 m_probeDeadlineMs = 0;
    bool m_probeDone = true;
    // 监控采样通道——跟探测通道一样只在工作线程里碰。连上就开，断开就关；
    // 服务器不允许 exec 时静默失败（状态栏上只是没有那行数字）。
    ssh_channel_struct *m_monitorChannel = nullptr;
    QByteArray m_monitorBuffer;

    // 端口转发的请求队列（GUI 线程 → 工作线程）。数据本身走 QByteArray 拷贝：
    // 转发的量级是数据库连接/HTTP 调试这种，不是大文件；真要传大文件走 SFTP。
    struct TunnelOpenRequest
    {
        int id = 0;
        QString host;
        quint16 port = 0;
    };
    struct ForwardRequest
    {
        int id = 0;
        QString address;
        quint16 port = 0;
    };
    // 每个通道待发给远端的字节上限。GUI 那边是 QTcpSocket，对端写得太快而
    // SSH 窗口没跟上时这里会涨；超过就直接断开，不无限吃内存。
    static constexpr int kMaxTunnelPending = 256 * 1024;
    std::atomic<int> m_nextTunnelId{1};
    QMutex m_tunnelMutex;
    QVector<TunnelOpenRequest> m_tunnelOpens;
    QVector<QPair<int, QByteArray>> m_tunnelWrites;
    QVector<int> m_tunnelCloses;
    QVector<ForwardRequest> m_forwardRequests;
    QVector<int> m_forwardCancels;

    // 只在工作线程里碰。
    struct TunnelState
    {
        ssh_channel_struct *channel = nullptr;
        QByteArray pending;
        quint64 bytesUp = 0;
        quint64 bytesDown = 0;
    };
    QHash<int, TunnelState> m_tunnels;
    QHash<quint16, int> m_forwardByPort;      // 服务端实际分配的端口 → forwardId
    QHash<int, quint16> m_forwardPortById;
    QHash<int, QString> m_forwardAddressById;
    // 跳板机回调结构体。libssh 只存指针不拷贝，所以必须活到连接结束，
    // 不能是 doConnect() 里的局部变量。
    ssh_jump_callbacks_struct m_jumpCallbacks{};
    sftp_session_struct *m_sftp = nullptr;

    // 键盘交互认证：worker 阻塞等待 GUI 填完，和 host key 确认同一套模式。
    QMutex m_kbdMutex;
    QStringList m_kbdAnswers;
    std::atomic<bool> m_kbdAnswered{false};
    std::atomic<bool> m_kbdAccepted{false};

    QMutex m_sftpMutex;
    QList<SftpTask> m_sftpTasks;
    std::atomic<bool> m_cancelTransfers{false};

    // 正在传的那一笔。传输是**分块**的：每轮 pump 只搬 kTransferBudgetMs
    // 那么久，剩下的下一轮接着搬——整块搬完再回来的话，终端在传大文件期间
    // 就是死的。
    struct ActiveTransfer
    {
        bool upload = false;
        int itemId = 0;
        QString tag;
        QString name;
        QString remotePath;
        QString localPath;
        sftp_file_struct *remote = nullptr;
        QFile *local = nullptr;
        quint64 done = 0;
        quint64 total = 0;
        // 源的 size/mtime——失败时写回账本要用。size 就是 total；mtime 上传
        // 时是本地文件的、下载时是远端的（remoteMtimeSec 那份）。
        quint64 sourceSize = 0;
        qint64 sourceMtimeSec = 0;
        // 从目标端已有的这个字节数接着传（断点续传）。
        quint64 resumedFrom = 0;
        // 编辑回传的并发保护：>0 时开始前核对远端 mtime。
        qint64 expectedRemoteMtimeSec = 0;
        // 下载时是源文件 mtime；上传且做了并发检查时，回传成功后更新为远端
        // 的新 mtime。给 sftpTransferCompleted() 用。
        qint64 remoteMtimeSec = 0;
        // 账本里有没有这个文件的记录。失败/中断时要更新 partialBytes，没开始
        // 记账的失败（比如目标端 mtime 检查没过）不该凭空写一条。
        bool journalStarted = false;
        QElapsedTimer clock;
        qint64 lastReportMs = -1;
    };
    ActiveTransfer m_transfer;
    bool m_transferActive = false;
    // 队列里出现过传输任务（用来决定跑完之后发不发 sftpTransferFinished）。
    bool m_transferBatch = false;
    // 已经结束的传输（按结束顺序）。只保留最近 kFinishedHistoryLimit 项——
    // 一万个文件传完之后没必要把每个文件名都留在内存里。新一批开始时清空。
    QVector<SftpTransferItem> m_finishedTransfers;
    static constexpr int kFinishedHistoryLimit = 200;
    // 面板上最多显示多少行排队项。剩下的靠 remaining 计数表达。
    static constexpr int kMaxQueuedRows = 100;
    // 这一批的累计计数（worker 线程）。新一批开始时清零。
    int m_batchDone = 0;
    int m_batchFailed = 0;
    // 队列快照的节流时钟：传一个几百文件的目录时，每完成一笔都发一份完整
    // 快照会让 GUI 线程一直在重建行。100ms 最多一份，期间的状态变化靠
    // m_queueDirty 在下一轮 pump 补发。
    QElapsedTimer m_lastQueueEmit;
    // 传输项 id 由 GUI 线程在入队时分配。递归展开时在 worker 线程里分配，
    // 两边都要原子。
    std::atomic<int> m_nextTransferItemId{1};
    // 入队发生在 GUI 线程，快照要在 worker 线程里发，所以只传一个"脏"标志。
    std::atomic<bool> m_queueDirty{false};
    std::atomic<bool> m_clearTransferHistory{false};
    // 断点续传账本。只在 worker 线程里碰。
    SftpResumeJournal m_resumeJournal;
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
