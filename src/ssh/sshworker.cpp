#include "ssh/sshworker.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QtGlobal>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QPair>
#include <QThread>

#include "core/proxydialer.h"
#include "ssh/sshjumpauth.h"

#include <libssh/callbacks.h>
#include <libssh/libssh.h>
#include <libssh/sftp.h>

// sftp_open() 的 accesstype 用的就是 POSIX 的 O_* 标志。Windows 上这些在
// <fcntl.h> 里同样有（MSVC 的 CRT 提供 _O_* 并 #define 了不带下划线的别名），
// 所以这个 include 不是 Unix 专属的。
#include <fcntl.h>

#ifndef Q_OS_WIN
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace {
// poll 等待数据的超时。不能太大——工作线程要靠这个循环回来
// 检查停止请求、待发数据和待应用的尺寸。
constexpr int kReadTimeoutMs = 100;
constexpr int kReadBufferSize = 16 * 1024;
// 一轮 pump 里最多花在传输上的时间。传输是分块的：搬这么久就回到主循环去
// 伺候终端，剩下的下一轮接着搬。整块搬完再回来的话，传一个大文件期间终端
// 完全是死的。
constexpr int kTransferBudgetMs = 50;
constexpr int kTransferChunk = 128 * 1024;
// 进度信号的最小间隔。传一个大文件时每块都发一次的话，跨线程队列连接会往
// GUI 线程灌几千个信号，状态栏那行字也跳得没法读。
constexpr int kProgressIntervalMs = 120;

#ifndef Q_OS_WIN
// 连接本机 ssh-agent 的 Unix socket。返回非阻塞 fd；失败返回 -1 并写日志。
// agent 协议是短请求/短响应，不需要 Qt 事件循环，直接在 worker 线程用
// send/recv 桥接即可。
int connectAgentSocket(const QByteArray &path)
{
    if (path.isEmpty())
        return -1;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= static_cast<int>(sizeof(addr.sun_path))) {
        ::close(fd);
        return -1;
    }
    std::memcpy(addr.sun_path, path.constData(), static_cast<size_t>(path.size()));
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        qWarning() << "[sshworker] 连接本机 ssh-agent 失败:" << QString::fromLocal8Bit(std::strerror(errno));
        ::close(fd);
        return -1;
    }
#ifdef SO_NOSIGPIPE
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    return fd;
}
#endif

// 目标系统探测脚本——**只读、不 sudo、不写任何东西**。输出一律
// `TT_KEY=value`，解析在 core/hostfacts.cpp（纯函数，有单元测试）。
//
// 为什么包一层 `sh -c '...'`：sshd 是用**登录 shell**执行 exec 命令的，用户
// 完全可能把登录 shell 设成 fish/csh，`for ... do ... done` 那种语法会直接
// 报错。包一层 sh 之后，不管登录 shell 是什么都能跑。脚本内容里刻意没有
// 单引号字符，外面这层单引号因此不会被截断。
//
// os-release 用 `.` source 而不是 grep：值里可能带空格和引号
// （`PRETTY_NAME="Ubuntu 24.04.1 LTS"`），source 之后 shell 已经去掉了引号，
// grep 还得再解一层转义。极简系统可能没有 /etc/os-release，退到
// /usr/lib/os-release。
//
// 顺手把部署要用的 family/包管理器/init/容器 一起采了——同一个脚本多跑几个
// 只读命令，成本基本为零，等到做套件部署时再连一次完全不值得。
const char kHostFactsProbeScript[] = R"SH(sh -c 'for f in /etc/os-release /usr/lib/os-release; do if [ -r "$f" ]; then . "$f"; break; fi; done; printf "TT_OS_ID=%s\n" "$ID"; printf "TT_OS_NAME=%s\n" "$NAME"; printf "TT_OS_PRETTY=%s\n" "$PRETTY_NAME"; printf "TT_OS_VERSION=%s\n" "$VERSION_ID"; printf "TT_OS_CODENAME=%s\n" "$VERSION_CODENAME"; printf "TT_SYS=%s\n" "$(uname -s)"; printf "TT_KERNEL=%s\n" "$(uname -r)"; printf "TT_ARCH=%s\n" "$(uname -m)"; printf "TT_INIT=%s\n" "$(cat /proc/1/comm 2>/dev/null)"; for p in apt-get dnf yum zypper apk pacman; do command -v "$p" >/dev/null 2>&1 && { printf "TT_PKG=%s\n" "$p"; break; }; done; command -v sudo >/dev/null 2>&1 && printf "TT_SUDO=1\n"; if [ -f /.dockerenv ] || [ -f /run/.containerenv ]; then printf "TT_CONTAINER=1\n"; fi')SH";

// 会话内监控的采样脚本。**只读 /proc，不装任何东西、不需要 sudo**。
// 起止标记让 C++ 侧能把"两块之间"的内容整块切出来；解析器只认自己认识的
// 行，多余输出（比如 df 的表头）会被忽略。
//
// 为什么走一条常驻通道而不是每 2 秒跑一次 exec：常驻循环只认证/开通道一次，
// 每轮就是 cat 几个 /proc 文件，开销可以忽略；每 2 秒开一次通道反而更贵。
// 每 2 秒一块。df/ps 行前面加标记：解析端不用猜"这一行是网卡还是挂载点"，
// df 的全部真实挂载点和两份 Top 进程（CPU / 内存）也一并带回来。
// ps 的 --sort 是 GNU 扩展，BusyBox 上没有；用 POSIX 的 sort 更稳。
const char kMonitorScript[] = R"SH(sh -c 'export LC_ALL=C; while :; do echo "@TT_MON_BEGIN@"; head -n 1 /proc/stat; grep -E "^(MemTotal|MemAvailable):" /proc/meminfo; cat /proc/net/dev; df -P -k 2>/dev/null | sed -e "1d" -e "s/^/DF /"; ps -eo pid=,pcpu=,pmem=,comm= 2>/dev/null | sort -k2 -nr | head -n 6 | sed "s/^/PS_CPU /"; ps -eo pid=,pcpu=,pmem=,comm= 2>/dev/null | sort -k3 -nr | head -n 6 | sed "s/^/PS_MEM /"; echo "@TT_MON_END@"; sleep 2; done')SH";
const QByteArray kMonitorBegin = QByteArrayLiteral("@TT_MON_BEGIN@");
const QByteArray kMonitorEnd = QByteArrayLiteral("@TT_MON_END@");

// 远端路径的父目录。QFileInfo 不能用——那是**本地**路径语义，Windows 上会
// 把 "/" 当成盘符相关的东西处理。
QString parentDir(const QString &path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    if (slash < 0)
        return QStringLiteral(".");
    return slash == 0 ? QStringLiteral("/") : path.left(slash);
}

QString joinRemote(const QString &base, const QString &name)
{
    if (base.isEmpty())
        return name;
    return base.endsWith(QLatin1Char('/')) ? base + name : base + QLatin1Char('/') + name;
}

QString sshError(ssh_session session)
{
    const char *msg = session ? ssh_get_error(session) : nullptr;
    return msg && *msg ? QString::fromUtf8(msg) : QCoreApplication::translate("SshWorker", "未知错误");
}
} // namespace

SshWorker::SshWorker(ConnectParams params, QObject *parent) : QThread(parent), m_params(std::move(params))
{
    // 队列连接跨线程传这两个类型，必须先注册——不注册的话信号在运行时被
    // 静默丢弃（Qt 只在控制台打一行 warning），界面上表现为"点了没反应"。
    qRegisterMetaType<SftpEntry>("SftpEntry");
    qRegisterMetaType<QVector<SftpEntry>>("QVector<SftpEntry>");
    qRegisterMetaType<SftpTransferItem>("SftpTransferItem");
    qRegisterMetaType<QVector<SftpTransferItem>>("QVector<SftpTransferItem>");
    qRegisterMetaType<SftpTransferQueue>("SftpTransferQueue");
    qRegisterMetaType<HostFacts>("HostFacts");
    qRegisterMetaType<QVector<int>>("QVector<int>");
}

SshWorker::~SshWorker()
{
    requestStop();
    // 最长等 kReadTimeoutMs 的几倍——工作线程每轮循环都会检查停止标志。
    if (!wait(2000)) {
        qWarning() << "SshWorker 线程没有在 2 秒内退出，强制终止";
        terminate();
        wait(500);
    }
}

void SshWorker::requestSftpList(const QString &path)
{
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({SftpTask::Type::List, path, QString()});
}

void SshWorker::requestSftpMkdir(const QString &path)
{
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({SftpTask::Type::Mkdir, path, QString()});
}

void SshWorker::requestSftpCreateFile(const QString &path)
{
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({SftpTask::Type::CreateFile, path, QString()});
}

void SshWorker::requestSftpRename(const QString &from, const QString &to)
{
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({SftpTask::Type::Rename, from, to});
}

void SshWorker::requestSftpRemove(const QString &path, bool isDir)
{
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({isDir ? SftpTask::Type::RemoveTree : SftpTask::Type::Unlink, path, QString()});
}

void SshWorker::requestSftpUpload(const QString &localPath, const QString &remoteDir, bool isDir,
                                  const QString &tag)
{
    if (localPath.isEmpty() || remoteDir.isEmpty())
        return;
    const QFileInfo info(localPath);
    SftpTask task;
    task.type = isDir ? SftpTask::Type::UploadTree : SftpTask::Type::Upload;
    task.path = localPath;
    task.other = joinRemote(remoteDir, info.fileName());
    task.tag = tag;
    // 目录本身不进队列列表：它只是一笔"展开"任务，真正的文件在展开后才
    // 出现。列表里放一个永远 0% 的目录行只会让人以为卡住了。
    if (!isDir) {
        task.itemId = m_nextTransferItemId.fetch_add(1);
        task.sizeHint = static_cast<quint64>(qMax<qint64>(0, info.size()));
    }
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append(task);
    m_cancelTransfers = false;
    m_queueDirty = true;
}

void SshWorker::requestSftpDownload(const QString &remotePath, const QString &localDir, bool isDir,
                                    const QString &tag)
{
    if (remotePath.isEmpty() || localDir.isEmpty())
        return;
    SftpTask task;
    task.type = isDir ? SftpTask::Type::DownloadTree : SftpTask::Type::Download;
    task.path = remotePath;
    task.other = QDir(localDir).filePath(remotePath.section(QLatin1Char('/'), -1));
    task.tag = tag;
    if (!isDir)
        task.itemId = m_nextTransferItemId.fetch_add(1);
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append(task);
    m_cancelTransfers = false;
    m_queueDirty = true;
}

void SshWorker::requestSftpDownloadTo(const QString &remotePath, const QString &localPath,
                                      const QString &tag)
{
    if (remotePath.isEmpty() || localPath.isEmpty())
        return;
    SftpTask task;
    task.type = SftpTask::Type::Download;
    task.path = remotePath;
    task.other = localPath;
    task.tag = tag;
    task.itemId = m_nextTransferItemId.fetch_add(1);
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append(task);
    m_cancelTransfers = false;
    m_queueDirty = true;
}

void SshWorker::requestSftpUploadEdit(const QString &localPath, const QString &remotePath,
                                      qint64 expectedRemoteMtimeSec, const QString &tag)
{
    if (localPath.isEmpty() || remotePath.isEmpty())
        return;
    SftpTask task;
    task.type = SftpTask::Type::Upload;
    task.path = localPath;
    task.other = remotePath;
    task.tag = tag;
    task.itemId = m_nextTransferItemId.fetch_add(1);
    task.sizeHint = static_cast<quint64>(qMax<qint64>(0, QFileInfo(localPath).size()));
    task.expectedRemoteMtimeSec = expectedRemoteMtimeSec;
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append(task);
    m_cancelTransfers = false;
    m_queueDirty = true;
}

void SshWorker::cancelSftpTransfers()
{
    // 只置标志，实际清队列/关句柄都在工作线程里做——sftp_file 句柄和 libssh
    // session 只能在那个线程上碰。
    m_cancelTransfers = true;
}

void SshWorker::clearSftpTransferHistory()
{
    // 跟取消一样只置标志：m_finishedTransfers 只在 worker 线程里读写。
    m_clearTransferHistory = true;
}

int SshWorker::openTunnel(const QString &destHost, quint16 destPort)
{
    const int id = m_nextTunnelId.fetch_add(1);
    QMutexLocker lock(&m_tunnelMutex);
    m_tunnelOpens.append({id, destHost, destPort});
    return id;
}

void SshWorker::sendTunnelData(int tunnelId, const QByteArray &data)
{
    if (data.isEmpty())
        return;
    QMutexLocker lock(&m_tunnelMutex);
    m_tunnelWrites.append({tunnelId, data});
}

void SshWorker::closeTunnel(int tunnelId)
{
    QMutexLocker lock(&m_tunnelMutex);
    m_tunnelCloses.append(tunnelId);
}

int SshWorker::requestRemoteForward(const QString &bindAddress, quint16 bindPort)
{
    const int id = m_nextTunnelId.fetch_add(1);
    QMutexLocker lock(&m_tunnelMutex);
    m_forwardRequests.append({id, bindAddress, bindPort});
    return id;
}

void SshWorker::cancelRemoteForward(int forwardId)
{
    QMutexLocker lock(&m_tunnelMutex);
    m_forwardCancels.append(forwardId);
}

void SshWorker::enqueueFront(const QVector<SftpTask> &tasks)
{
    QMutexLocker lock(&m_sftpMutex);
    for (int i = tasks.size() - 1; i >= 0; --i)
        m_sftpTasks.prepend(tasks.at(i));
}

int SshWorker::queueSize()
{
    QMutexLocker lock(&m_sftpMutex);
    return static_cast<int>(m_sftpTasks.size());
}

void SshWorker::requestStop()
{
    m_stopRequested = true;
    // 万一线程正卡在等待主机指纹确认上，也要能放行出去。
    m_hostKeyAnswered = true;
    m_hostKeyAccepted = false;
}

void SshWorker::sendData(const QByteArray &data)
{
    if (data.isEmpty())
        return;
    QMutexLocker lock(&m_outMutex);
    m_pendingOut.append(data);
}

void SshWorker::resizePty(int cols, int rows)
{
    if (cols <= 0 || rows <= 0)
        return;
    m_pendingCols = cols;
    m_pendingRows = rows;
    m_resizePending = true;
}

void SshWorker::answerHostKey(bool accepted, bool remember)
{
    m_hostKeyAccepted = accepted;
    m_hostKeyRemember = remember;
    m_hostKeyAnswered = true;
}

void SshWorker::answerKeyboardInteractive(bool accepted, const QStringList &answers)
{
    QMutexLocker lock(&m_kbdMutex);
    m_kbdAnswers = answers;
    m_kbdAccepted = accepted;
    m_kbdAnswered = true;
}

void SshWorker::run()
{
    QString error;
    if (!doConnect(&error) || !verifyHostKey(&error) || !authenticate(&error)) {
        closeSession();
        if (!m_stopRequested)
            emit errorOccurred(error);
        emit disconnected();
        return;
    }

    // 一次性命令模式：批量执行不打开终端，也不做系统探测/监控——给每台
    // 机器开一条完整会话只为跑一条命令，代价太大，而且那些通道对结果没意义。
    if (!m_params.execCommand.isEmpty()) {
        runExecCommand();
        closeSession();
        emit disconnected();
        return;
    }

    if (m_params.forwardAgent && !setupAgentForwarding(&error)) {
        closeSession();
        if (!m_stopRequested)
            emit errorOccurred(error);
        emit disconnected();
        return;
    }

    if (!openShell(&error)) {
        closeSession();
        if (!m_stopRequested)
            emit errorOccurred(error);
        emit disconnected();
        return;
    }

    emit connected();
    // 终端已经可以用了，再做系统探测——探测走独立 exec 通道、非阻塞，
    // 不占用终端那条 channel，也不阻塞用户敲字。见 startHostFactsProbe()。
    startHostFactsProbe();
    startMonitor();
    pumpLoop();
    closeSession();
    emit disconnected();
}

bool SshWorker::doConnect(QString *error)
{
    m_session = ssh_new();
    if (m_session == nullptr) {
        *error = tr("无法创建 SSH 会话");
        return false;
    }

    // 先吃 ~/.ssh/config——用户在那里配的 HostName/User/Port/IdentityFile/
    // ProxyJump 等等全部生效，我们不重新实现一份解析。**必须在设置我们自己
    // 的选项之前调**：libssh 的 config 解析不会覆盖已经显式设过的选项，
    // 顺序反了的话用户 config 里的值会盖掉界面上填的。
    ssh_options_set(m_session, SSH_OPTIONS_HOST, m_params.host.toUtf8().constData());
    if (ssh_options_parse_config(m_session, nullptr) != SSH_OK) {
        // 没有 ~/.ssh/config 或者里面有语法错误都会走到这里。不是致命错误，
        // 继续用界面上填的参数连。
        qWarning() << "解析 ~/.ssh/config 失败，忽略：" << sshError(m_session);
    }

    const QByteArray host = m_params.host.toUtf8();
    ssh_options_set(m_session, SSH_OPTIONS_HOST, host.constData());
    // 连接超时：没有上限的话，一个不可达的地址在批量执行里会把整个队列
    // 拖死（ssh_connect() 是阻塞的，requestStop() 也打断不了它）。
    long connectTimeoutSec = 10;
    ssh_options_set(m_session, SSH_OPTIONS_TIMEOUT, &connectTimeoutSec);

    if (m_params.port != 0) {
        unsigned int port = m_params.port;
        ssh_options_set(m_session, SSH_OPTIONS_PORT, &port);
    }
    if (!m_params.username.isEmpty()) {
        const QByteArray user = m_params.username.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_USER, user.constData());
    }
    if (!m_params.privateKeyPath.isEmpty()) {
        const QByteArray key = m_params.privateKeyPath.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_ADD_IDENTITY, key.constData());
    }
    if (!m_params.knownHostsPath.isEmpty()) {
        // 只在调用方显式给了路径时改；否则保持 libssh 的默认行为。测试里
        // 用它把测试主机的指纹写到隔离目录，不污染用户自己的 known_hosts。
        const QByteArray knownHosts = m_params.knownHostsPath.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_KNOWNHOSTS, knownHosts.constData());
    }
    if (m_params.proxy.isEnabled()) {
        // 代理与跳板机二选一。对话框那边已经做成互斥，这里再兜一层：账号同步
        // 过来的存量数据、或者别的客户端写的数据里可能两条都有，这种情况
        // **以代理为准并明确记一条日志**——静默不生效比报错更难查。
        if (!m_params.jumpHost.isEmpty()) {
            qWarning() << "[sshworker] 同时配置了代理和跳板机，跳板机被忽略（代理优先）:"
                       << m_params.proxy.describe();
        }
        if (!dialProxyConnection(error))
            return false;
    } else if (!m_params.jumpHost.isEmpty()) {
        // 原生 ProxyJump，不是拿 ProxyCommand 凑出来的——libssh 0.11 起支持。
        const QByteArray jump = m_params.jumpHost.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_PROXYJUMP, jump.constData());

        // **必须给跳板机注册认证回调。** libssh 为跳板机另开一个 session，
        // 那个 session 不继承主 session 的 identity/password；不注册的话它只
        // 能靠 agent 和 ~/.ssh 里的默认 key，两者都没有时连接直接被重置——
        // 实测报的是 "Socket error: 连接被对方重置"，看起来像网络问题，其实
        // 是跳板机认证失败，很容易误判。
        m_jumpCallbacks.userdata = this;
        m_jumpCallbacks.before_connection = nullptr;
        m_jumpCallbacks.verify_knownhost = &SshWorker::jumpVerifyKnownHost;
        m_jumpCallbacks.authenticate = &SshWorker::jumpAuthenticate;
        ssh_options_set(m_session, SSH_OPTIONS_PROXYJUMP_CB_LIST_APPEND, &m_jumpCallbacks);
    }

    if (ssh_connect(m_session) != SSH_OK) {
        *error = tr("连接失败：%1").arg(sshError(m_session));
        return false;
    }
    return true;
}

bool SshWorker::dialProxyConnection(QString *error)
{
    const quint16 port = m_params.port != 0 ? m_params.port : 22;
    qInfo() << "[sshworker] 经代理连接:" << m_params.proxy.describe() << "->" << m_params.host << port;
    const ProxyDialResult dial =
        dialThroughProxy(m_params.proxy, m_params.proxyPassword, m_params.host, port);
    if (!dial.ok()) {
        *error = tr("通过代理连接失败：%1").arg(dial.error);
        return false;
    }

    // 把已经连好的 fd 交给 libssh——SSH_OPTIONS_FD 收的就是 socket_t*。
    // **所有权从这一刻起归 libssh**（ssh_free() 会关掉它），后面无论成功
    // 失败我们都不能再 close(),否则就是 double close。
    //
    // SSH_OPTIONS_HOST 仍然填真实主机（上面已经设过）：指纹校验、known_hosts
    // 匹配靠的都是它，不是我们实际连上的那个代理地址。
    socket_t fd = static_cast<socket_t>(dial.fd);
    if (ssh_options_set(m_session, SSH_OPTIONS_FD, &fd) != SSH_OK) {
        *error = tr("无法把代理连接交给 libssh：%1").arg(sshError(m_session));
        return false;
    }

    // ~/.ssh/config 里可能写了 ProxyCommand（ssh_options_parse_config() 会读
    // 进来）。那是"另起一个进程替我们连"的另一条路，与我们给的 fd 互斥；
    // 用户既然在界面上明确选了代理，就把 config 里的 ProxyCommand 挡掉，
    // 免得到时候连的方式跟界面上显示的不一致。
    ssh_options_set(m_session, SSH_OPTIONS_PROXYCOMMAND, "none");
    return true;
}

int SshWorker::jumpAuthenticate(ssh_session_struct *session, void *userdata)
{
    auto *self = static_cast<SshWorker *>(userdata);
    // 认证顺序和"跳板机必须已经在 known_hosts 里"的取舍见 ssh/sshjumpauth.h，
    // 「测试连接」那条路用的是同一份实现，不能各写一套。
    const SshJumpCredentials credentials{self->m_params.jumpPrivateKeyPath, self->m_params.jumpPassword};
    return sshJumpAuthenticate(session, credentials);
}

int SshWorker::jumpVerifyKnownHost(ssh_session_struct *session, void *userdata)
{
    Q_UNUSED(userdata)
    return sshJumpVerifyKnownHost(session);
}

namespace
{
QString fingerprintOfKey(ssh_key key);

QString oldFingerprintFromKnownHosts(const QString &host, quint16 port, const QString &configuredPath)
{
    // libssh 的 ssh_session_get_known_hosts_entry() 在 CHANGED 状态下不保证
    // 把旧条目带回来（实测 entry 为空）。这里直接读 known_hosts 逐行交给
    // ssh_known_hosts_parse_line() 匹配：它处理 [host]:port、通配符和
    // HashKnownHosts 的哈希条目，比我们自己拆字段可靠。
    QString path = configuredPath;
    if (path.isEmpty())
        path = QDir::homePath() + QStringLiteral("/.ssh/known_hosts");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    const QString hostToken = port == 22 ? host : QStringLiteral("[%1]:%2").arg(host).arg(port);
    const QByteArray hostBytes = hostToken.toUtf8();
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        struct ssh_knownhosts_entry *entry = nullptr;
        // 注意：ssh_known_hosts_parse_line() 返回的是 SSH_OK(0)，不是
        // enum ssh_known_hosts_e 的 SSH_KNOWN_HOSTS_OK(1)。这里比错常量会
        // 永远拿不到旧指纹（实测踩过）。
        const int parseResult = ssh_known_hosts_parse_line(hostBytes.constData(), line.constData(), &entry);
        if (parseResult == SSH_OK && entry != nullptr) {
            const QString fingerprint = fingerprintOfKey(entry->publickey);
            ssh_knownhosts_entry_free(entry);
            if (!fingerprint.isEmpty())
                return fingerprint;
        }
        if (entry != nullptr)
            ssh_knownhosts_entry_free(entry);
    }
    return {};
}

QString fingerprintOfKey(ssh_key key)
{
    if (key == nullptr)
        return {};
    unsigned char *hash = nullptr;
    size_t hashLen = 0;
    QString fingerprint;
    if (ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &hashLen) == 0) {
        char *text = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hashLen);
        if (text != nullptr) {
            fingerprint = QString::fromUtf8(text);
            ssh_string_free_char(text);
        }
        ssh_clean_pubkey_hash(&hash);
    }
    return fingerprint;
}
} // namespace

bool SshWorker::verifyHostKey(QString *error)
{
    HostKeyStatus status = HostKeyStatus::Error;
    switch (ssh_session_is_known_server(m_session)) {
    case SSH_KNOWN_HOSTS_OK:
        return true; // 认识而且没变，直接过，不打扰用户
    case SSH_KNOWN_HOSTS_NOT_FOUND: // known_hosts 文件本身不存在
    case SSH_KNOWN_HOSTS_UNKNOWN:
        status = HostKeyStatus::Unknown;
        break;
    case SSH_KNOWN_HOSTS_CHANGED:
        status = HostKeyStatus::Changed;
        break;
    case SSH_KNOWN_HOSTS_OTHER:
        status = HostKeyStatus::Other;
        break;
    default:
        *error = tr("主机指纹校验出错：%1").arg(sshError(m_session));
        return false;
    }

    // 取指纹给用户看。SHA256 是现在的惯例，跟 OpenSSH 显示的格式一致。
    ssh_key key = nullptr;
    if (ssh_get_server_publickey(m_session, &key) != SSH_OK) {
        *error = tr("无法读取服务器公钥：%1").arg(sshError(m_session));
        return false;
    }
    const QString fingerprint = fingerprintOfKey(key);
    ssh_key_free(key);

    // 指纹变化时把本地记录里的旧指纹也取出来，让用户能真正"并列核对"，
    // 而不是只看到一行新指纹、无从比对。libssh 的 known_hosts 条目里带
    // 旧公钥；拿不到就留空，对话框仍然显示新指纹和警告。
    QString oldFingerprint;
    if (status == HostKeyStatus::Changed || status == HostKeyStatus::Other)
        oldFingerprint = oldFingerprintFromKnownHosts(m_params.host, m_params.port, m_params.knownHostsPath);

    // 批量执行：未知/变更的指纹直接失败，不弹窗。批量为每台机器弹一个
    // "是否信任"没法用，而自动接受未知指纹等于把 TOFU 保护关掉。让用户先用
    // 普通连接确认这台主机，是唯一安全的做法。
    if (m_params.rejectUnknownHostKey) {
        *error = tr("主机指纹未确认（%1）。批量执行不会自动接受，请先用普通连接确认这台主机。")
                     .arg(fingerprint);
        return false;
    }

    // 交给 GUI 线程决定。**不能自作主张接受**——指纹变化可能是中间人。
    m_hostKeyAnswered = false;
    emit hostKeyConfirmationNeeded(status, fingerprint, oldFingerprint, m_params.host, m_params.port);
    while (!m_hostKeyAnswered.load())
        QThread::msleep(50);

    if (!m_hostKeyAccepted.load()) {
        *error = tr("用户拒绝了服务器指纹");
        return false;
    }
    if (m_hostKeyRemember.load() && ssh_session_update_known_hosts(m_session) != SSH_OK)
        qWarning() << "写入 known_hosts 失败：" << sshError(m_session);
    return true;
}

bool SshWorker::authenticate(QString *error)
{
    // 加密私钥：口令存在系统密钥链里（见 sshkeymanager::passphraseRef）。
    // 用显式 import + ssh_userauth_publickey，而不是让 auto 去猜——auto 没有
    // 口令回调，遇到加密 key 只会失败。
    if (!m_params.privateKeyPath.isEmpty() && !m_params.keyPassphrase.isEmpty()) {
        ssh_key key = nullptr;
        const QByteArray pass = m_params.keyPassphrase.toUtf8();
        if (ssh_pki_import_privkey_file(m_params.privateKeyPath.toUtf8().constData(), pass.constData(), nullptr,
                                        nullptr, &key)
            == SSH_OK) {
            const int keyResult = ssh_userauth_publickey(m_session, nullptr, key);
            ssh_key_free(key);
            if (keyResult == SSH_AUTH_SUCCESS)
                return true;
        }
    }

    // 先试 ssh-agent。FIDO2/SK 密钥的私钥在硬件里，只能由 agent 签名；
    // 注意：libssh 0.12 在当前环境实测 agent 认证返回 DENIED（普通 key 也
    // 一样），所以硬件密钥认证目前仍受后端限制，见 docs/ARCHITECTURE.md
    // 的 P2 安全一节；这条调用保留给支持 agent 的 libssh/agent 组合。
    int rc = ssh_userauth_agent(m_session, nullptr);
    if (rc == SSH_AUTH_SUCCESS)
        return true;

    // 顺序跟 OpenSSH 客户端一致：先公钥（agent 和 ~/.ssh 里的默认 key、以及
    // 上面 ADD_IDENTITY 加进去的那个），再密码。公钥能过就不会去问密码。
    rc = ssh_userauth_publickey_auto(m_session, nullptr, nullptr);
    if (rc == SSH_AUTH_SUCCESS)
        return true;

    if (!m_params.password.isEmpty()) {
        const QByteArray password = m_params.password.toUtf8();
        rc = ssh_userauth_password(m_session, nullptr, password.constData());
        if (rc == SSH_AUTH_SUCCESS)
            return true;
    }

    // 键盘交互（很多 TOTP/2FA 走这条）。服务器可能一次给多个 prompt（密码 +
    // 验证码），按顺序交给 GUI；用户填完/取消后由 answerKeyboardInteractive()
    // 放行。没有 prompt 的轮次直接继续，不弹空对话框。
    rc = ssh_userauth_kbdint(m_session, nullptr, nullptr);
    while (rc == SSH_AUTH_INFO) {
        const int promptCount = ssh_userauth_kbdint_getnprompts(m_session);
        if (promptCount <= 0) {
            rc = ssh_userauth_kbdint(m_session, nullptr, nullptr);
            continue;
        }

        const char *nameUtf8 = ssh_userauth_kbdint_getname(m_session);
        const char *instructionUtf8 = ssh_userauth_kbdint_getinstruction(m_session);
        const QString name = nameUtf8 != nullptr ? QString::fromUtf8(nameUtf8) : QString();
        const QString instruction =
            instructionUtf8 != nullptr ? QString::fromUtf8(instructionUtf8) : QString();
        QStringList prompts;
        QVector<int> echoFlags;
        QStringList answers(promptCount);
        QStringList askPrompts;
        QVector<int> askEchoFlags;
        QVector<int> askIndexes;
        for (int i = 0; i < promptCount; ++i) {
            char echo = 0;
            const char *prompt = ssh_userauth_kbdint_getprompt(m_session, i, &echo);
            const QString text = QString::fromUtf8(prompt != nullptr ? prompt : "");
            prompts.append(text);
            echoFlags.append(echo != 0 ? 1 : 0);
            // 已经保存过密码时，PAM 的 "Password:" 不再重复问用户，只把
            // TOTP/验证码等需要用户在场的 prompt 弹出来。密码为空时保留
            // 原行为，密码框和验证码一起问。
            if (!m_params.password.isEmpty() && text.contains(QStringLiteral("password"), Qt::CaseInsensitive)) {
                answers[i] = m_params.password;
            } else {
                askPrompts.append(text);
                askEchoFlags.append(echo != 0 ? 1 : 0);
                askIndexes.append(i);
            }
        }

        if (!askPrompts.isEmpty()) {
            {
                QMutexLocker lock(&m_kbdMutex);
                m_kbdAnswers.clear();
                m_kbdAccepted = false;
                m_kbdAnswered = false;
            }
            emit keyboardInteractivePrompt(name, instruction, askPrompts, askEchoFlags);
            while (!m_kbdAnswered.load() && !m_stopRequested.load())
                QThread::msleep(50);
            if (!m_kbdAnswered.load() || !m_kbdAccepted.load()) {
                *error = tr("用户取消了 SSH 验证");
                return false;
            }
            QStringList askedAnswers;
            {
                QMutexLocker lock(&m_kbdMutex);
                askedAnswers = m_kbdAnswers;
            }
            if (askedAnswers.size() != askPrompts.size()) {
                *error = tr("SSH 验证应答数量不正确");
                return false;
            }
            for (int j = 0; j < askIndexes.size(); ++j)
                answers[askIndexes.at(j)] = askedAnswers.at(j);
        }

        for (int i = 0; i < promptCount; ++i) {
            const QByteArray answer = answers.at(i).toUtf8();
            if (ssh_userauth_kbdint_setanswer(m_session, i, answer.constData()) != SSH_OK) {
                *error = tr("提交 SSH 验证应答失败：%1").arg(sshError(m_session));
                return false;
            }
        }
        rc = ssh_userauth_kbdint(m_session, nullptr, nullptr);
    }
    if (rc == SSH_AUTH_SUCCESS)
        return true;

    if (!m_params.privateKeyPath.isEmpty() && m_params.password.isEmpty()) {
        // 加密私钥没保存口令时，所有认证方式都会失败；直接给出可操作的入口，
        // 而不是只留一句 "Access denied"。
        *error = tr("认证失败：%1。如果私钥有口令，请到 设置 › 安全与密钥链 › SSH 密钥 "
                    "里设置口令，或把密钥加入 ssh-agent（FIDO2/SK 需要 agent）。")
                     .arg(sshError(m_session));
    } else {
        *error = tr("认证失败：%1").arg(sshError(m_session));
    }
    return false;
}

bool SshWorker::openShell(QString *error)
{
    m_channel = ssh_channel_new(m_session);
    if (m_channel == nullptr || ssh_channel_open_session(m_channel) != SSH_OK) {
        *error = tr("打开会话通道失败：%1").arg(sshError(m_session));
        return false;
    }
    if (m_params.forwardAgent && ssh_channel_request_auth_agent(m_channel) != SSH_OK) {
        // 服务器可能关掉了 AllowAgentForwarding。会话本身还能用，不把连接
        // 判死，但要让用户从日志知道转发没有生效。
        qWarning() << "[sshworker] 服务器拒绝了 agent 转发请求，继续普通会话";
    }
    if (ssh_channel_request_pty_size(m_channel, "xterm-256color", m_params.cols, m_params.rows) != SSH_OK) {
        *error = tr("申请 pty 失败：%1").arg(sshError(m_session));
        return false;
    }
    if (ssh_channel_request_shell(m_channel) != SSH_OK) {
        *error = tr("启动 shell 失败：%1").arg(sshError(m_session));
        return false;
    }

    if (!m_params.loginCommand.isEmpty()) {
        // 跟原来 `ssh -t "cmd; exec $SHELL -l"` 同样的语义：跑完这条命令再
        // exec 一个登录 shell 接手。不接 exec 的话命令一结束整个会话就没了
        // ——设计稿里那个 `tmux attach || tmux new` 的例子要的是"登录后执行
        // 一下，然后正常继续用这个会话"。
        const QByteArray line = QStringLiteral("%1; exec $SHELL -l\n").arg(m_params.loginCommand).toUtf8();
        ssh_channel_write(m_channel, line.constData(), static_cast<uint32_t>(line.size()));
    }
    return true;
}

bool SshWorker::runExecCommand()
{
    const qint64 startedMs = QDateTime::currentMSecsSinceEpoch();
    auto finish = [this, startedMs](bool ok, int exitCode, const QByteArray &out, const QByteArray &err,
                                    const QString &error, bool truncated) {
        emit commandFinished(ok, exitCode, QString::fromUtf8(out), QString::fromUtf8(err), error, truncated,
                             QDateTime::currentMSecsSinceEpoch() - startedMs);
    };

    m_channel = ssh_channel_new(m_session);
    if (m_channel == nullptr || ssh_channel_open_session(m_channel) != SSH_OK) {
        const QString message = tr("打开会话通道失败：%1").arg(sshError(m_session));
        if (m_channel != nullptr) {
            ssh_channel_free(m_channel);
            m_channel = nullptr;
        }
        finish(false, -1, {}, {}, message, false);
        return false;
    }
    const QByteArray command = m_params.execCommand.toUtf8();
    if (ssh_channel_request_exec(m_channel, command.constData()) != SSH_OK) {
        const QString message = tr("执行命令失败：%1").arg(sshError(m_session));
        ssh_channel_free(m_channel);
        m_channel = nullptr;
        finish(false, -1, {}, {}, message, false);
        return false;
    }

    // 输出上限：一次批量执行可能是几十台机器，某条命令狂刷日志时不能把
    // 内存吃光；超了继续读（把通道读空）但不再保留。
    constexpr int kMaxOutputBytes = 2 * 1024 * 1024;
    QByteArray out;
    QByteArray err;
    bool truncated = false;
    auto append = [&](QByteArray &target, const char *data, int size) {
        if (target.size() >= kMaxOutputBytes) {
            truncated = true;
            return;
        }
        const int take = qMin(size, kMaxOutputBytes - int(target.size()));
        target.append(data, take);
        if (take < size)
            truncated = true;
    };

    char buffer[16 * 1024];
    bool readFailed = false;
    while (!m_stopRequested.load()) {
        bool readAny = false;
        const int outN = ssh_channel_read_nonblocking(m_channel, buffer, sizeof(buffer), 0);
        if (outN > 0) {
            append(out, buffer, outN);
            readAny = true;
        } else if (outN == SSH_ERROR) {
            readFailed = true;
            break;
        }
        const int errN = ssh_channel_read_nonblocking(m_channel, buffer, sizeof(buffer), 1);
        if (errN > 0) {
            append(err, buffer, errN);
            readAny = true;
        } else if (errN == SSH_ERROR) {
            readFailed = true;
            break;
        }
        if (ssh_channel_is_eof(m_channel))
            break;
        // 非阻塞轮询：既要收输出，也要能定期看停止标志。
        if (!readAny)
            QThread::msleep(10);
    }

    if (m_stopRequested.load()) {
        if (m_channel != nullptr) {
            ssh_channel_free(m_channel);
            m_channel = nullptr;
        }
        finish(false, -1, out, err, tr("已取消"), truncated);
        return false;
    }

    int exitCode = -1;
    if (m_channel != nullptr) {
        exitCode = ssh_channel_get_exit_status(m_channel);
        if (ssh_channel_is_open(m_channel))
            ssh_channel_close(m_channel);
        ssh_channel_free(m_channel);
        m_channel = nullptr;
    }
    if (readFailed) {
        finish(false, exitCode, out, err, tr("读取命令输出失败：%1").arg(sshError(m_session)), truncated);
        return false;
    }
    finish(true, exitCode, out, err, QString(), truncated);
    return true;
}

void SshWorker::startHostFactsProbe()
{
    // 只在工作线程里调（run() 里、emit connected 之后）。开一条独立的
    // exec 通道：不开 pty、不写 stdin，命令结束通道自然 EOF。
    m_probeChannel = ssh_channel_new(m_session);
    if (m_probeChannel == nullptr)
        return;
    if (ssh_channel_open_session(m_probeChannel) != SSH_OK) {
        ssh_channel_free(m_probeChannel);
        m_probeChannel = nullptr;
        return;
    }
    if (ssh_channel_request_exec(m_probeChannel, kHostFactsProbeScript) != SSH_OK) {
        // 有些账号被限制成 sftp-only / 只允许 shell 不允许 exec（authorized_keys
        // 的 command= 或 sshd 的 ForceCommand）。这不是连接失败——探测拿不到
        // 就安静收场，终端照常用。
        ssh_channel_free(m_probeChannel);
        m_probeChannel = nullptr;
        return;
    }
    m_probeOutput.clear();
    m_probeDeadlineMs = QDateTime::currentMSecsSinceEpoch() + 5000;
    m_probeDone = false;
}

void SshWorker::pumpHostFactsProbe()
{
    if (m_probeDone || m_probeChannel == nullptr)
        return;

    // 非阻塞读，每轮最多搬 kReadBufferSize——探测输出本来就是几百字节，
    // 这里主要是防御一个坏掉的远端往 stdout 里灌东西。
    char buffer[kReadBufferSize];
    while (m_probeOutput.size() < 8192) {
        const int n = ssh_channel_read_nonblocking(m_probeChannel, buffer, sizeof(buffer), 0);
        if (n <= 0)
            break;
        m_probeOutput.append(buffer, n);
    }

    const bool timedOut = QDateTime::currentMSecsSinceEpoch() > m_probeDeadlineMs;
    if (timedOut || m_probeOutput.size() >= 8192 || ssh_channel_is_eof(m_probeChannel)
        || ssh_channel_is_closed(m_probeChannel)) {
        finishHostFactsProbe();
    }
}

void SshWorker::finishHostFactsProbe()
{
    m_probeDone = true;
    if (m_probeChannel != nullptr) {
        if (ssh_channel_is_open(m_probeChannel))
            ssh_channel_close(m_probeChannel);
        ssh_channel_free(m_probeChannel);
        m_probeChannel = nullptr;
    }

    // 超时/被截断时也照样解析——已经收到的 TT_ 行仍然是有效信息（比如
    // os-release 读到了、uname 还没读到时，至少列表上能有发行版图标）。
    const HostFacts facts = hostFactsFromProbe(m_probeOutput);
    m_probeOutput.clear();
    if (facts.isValid())
        emit hostFactsDetected(facts);
}

void SshWorker::drainTunnelRequests()
{
    QVector<TunnelOpenRequest> opens;
    QVector<QPair<int, QByteArray>> writes;
    QVector<int> closes;
    QVector<ForwardRequest> forwards;
    QVector<int> cancels;
    {
        QMutexLocker lock(&m_tunnelMutex);
        opens.swap(m_tunnelOpens);
        writes.swap(m_tunnelWrites);
        closes.swap(m_tunnelCloses);
        forwards.swap(m_forwardRequests);
        cancels.swap(m_forwardCancels);
    }

    // 本地转发 / 动态代理：开一条 direct-tcpip 通道。这个调用会等服务端回
    // 确认（一个 RTT），所以只在用户点"开启"时发生一次；代价是终端会有
    // 几十毫秒不响应，可以接受——不走它就不会有别的办法（libssh 没有这个
    // 请求的异步版本）。
    for (const TunnelOpenRequest &req : opens) {
        ssh_channel channel = ssh_channel_new(m_session);
        const QByteArray host = req.host.toUtf8();
        if (channel == nullptr
            || ssh_channel_open_forward(channel, host.constData(), req.port, "127.0.0.1", 0) != SSH_OK) {
            if (channel != nullptr) {
                if (ssh_channel_is_open(channel))
                    ssh_channel_close(channel);
                ssh_channel_free(channel);
            }
            emit tunnelOpenFailed(req.id, tr("无法建立转发通道：%1").arg(sshError(m_session)));
            continue;
        }
        TunnelState state;
        state.channel = channel;
        m_tunnels.insert(req.id, state);
        emit tunnelOpened(req.id);
    }

    for (const QPair<int, QByteArray> &write : writes) {
        auto it = m_tunnels.find(write.first);
        if (it == m_tunnels.end())
            continue;
        if (it->pending.size() + write.second.size() > kMaxTunnelPending) {
            closeTunnelChannel(write.first);
            continue;
        }
        it->pending.append(write.second);
    }

    for (int id : closes)
        closeTunnelChannel(id);

    // 远程转发：请服务端在远端监听。GatewayPorts/AllowTcpForwarding 关着的
    // 服务器会直接拒绝，把原因如实报给界面。
    for (const ForwardRequest &req : forwards) {
        const QByteArray address = req.address.toUtf8();
        int boundPort = -1;
        const int rc = ssh_channel_listen_forward(m_session, address.isEmpty() ? nullptr : address.constData(),
                                                  req.port, &boundPort);
        if (rc != SSH_OK) {
            emit remoteForwardFailed(req.id, tr("服务端不允许在远端监听端口：%1").arg(sshError(m_session)));
            continue;
        }
        // libssh 0.11/10 的 ssh_channel_listen_forward() 在"请求一个固定端口"
        // 时经常返回 SSH_OK 但**不回填** bound_port（实测 -1）。请求成功就是
        // 成功了，固定端口按请求值算——不能因为输出参数没填就报失败，否则
        // 服务端明明已经监听了，界面却显示失败、进来的连接也认不出。
        if (boundPort <= 0)
            boundPort = req.port;
        if (boundPort <= 0) {
            emit remoteForwardFailed(
                req.id, tr("服务端没有返回实际监听端口，请给这条规则填一个固定的远端端口。"));
            continue;
        }
        m_forwardByPort.insert(quint16(boundPort), req.id);
        m_forwardPortById.insert(req.id, quint16(boundPort));
        m_forwardAddressById.insert(req.id, req.address);
        emit remoteForwardReady(req.id, quint16(boundPort));
    }

    for (int id : cancels) {
        const quint16 port = m_forwardPortById.take(id);
        const QString address = m_forwardAddressById.take(id);
        if (port != 0)
            ssh_channel_cancel_forward(m_session, address.toUtf8().constData(), port);
        m_forwardByPort.remove(port);
    }
}

void SshWorker::pumpTunnels()
{
    QVector<int> dead;
    for (auto it = m_tunnels.begin(); it != m_tunnels.end(); ++it) {
        TunnelState &state = it.value();
        ssh_channel channel = state.channel;
        if (channel == nullptr) {
            dead.append(it.key());
            continue;
        }

        // 写：只写对端窗口允许的量。窗口为 0 时留着，下一轮再写——不能直接
        // ssh_channel_write() 一大块，那会把整个工作线程（连同终端）堵住。
        if (!state.pending.isEmpty()) {
            const uint32_t window = ssh_channel_window_size(channel);
            const int writable = qMin(state.pending.size(), int(window));
            if (writable > 0) {
                const int written = ssh_channel_write(channel, state.pending.constData(), writable);
                if (written == SSH_ERROR) {
                    dead.append(it.key());
                    continue;
                }
                if (written > 0) {
                    state.pending.remove(0, written);
                    state.bytesUp += quint64(written);
                }
            }
        }

        // 读：每轮每个通道最多搬 256KB，避免一条高速隧道把终端饿死。
        char buffer[32 * 1024];
        int budget = 256 * 1024;
        while (budget > 0) {
            const int n = ssh_channel_read_nonblocking(channel, buffer, sizeof(buffer), 0);
            if (n <= 0)
                break;
            budget -= n;
            state.bytesDown += quint64(n);
            emit tunnelData(it.key(), QByteArray(buffer, n));
        }
        if (ssh_channel_is_eof(channel) || !ssh_channel_is_open(channel))
            dead.append(it.key());
    }
    for (int id : dead)
        closeTunnelChannel(id);

    // 远端转发：接受对端连进来的通道。一次最多接 8 条，剩下的下一轮继续，
    // 别让一大批连接把这一轮占满。
    for (int i = 0; i < 8; ++i) {
        int destPort = 0;
        ssh_channel channel = ssh_channel_accept_forward(m_session, 0, &destPort);
        if (channel == nullptr)
            break;
        const int forwardId = m_forwardByPort.value(quint16(destPort), 0);
        if (forwardId == 0) {
            // 不认识的端口（比如用户刚把规则删了、但服务端还有一条在途连接）。
            if (ssh_channel_is_open(channel))
                ssh_channel_close(channel);
            ssh_channel_free(channel);
            continue;
        }
        const int tunnelId = m_nextTunnelId.fetch_add(1);
        TunnelState state;
        state.channel = channel;
        m_tunnels.insert(tunnelId, state);
        emit remoteForwardIncoming(forwardId, tunnelId);
    }
}

void SshWorker::closeTunnelChannel(int tunnelId)
{
    auto it = m_tunnels.find(tunnelId);
    if (it == m_tunnels.end())
        return;
    ssh_channel channel = it.value().channel;
    m_tunnels.erase(it);
    if (channel != nullptr) {
        // 会话已经断了就别再发 close——ssh_channel_close() 会等对端回包，
        // 在一条死连接上可能一直挂到超时，把工作线程堵在退出路径上。
        if (m_session != nullptr && ssh_is_connected(m_session) && ssh_channel_is_open(channel))
            ssh_channel_close(channel);
        ssh_channel_free(channel);
    }
    emit tunnelClosed(tunnelId);
}

void SshWorker::closeAllTunnels()
{
    const QList<int> ids = m_tunnels.keys();
    for (int id : ids)
        closeTunnelChannel(id);

    if (m_session != nullptr && ssh_is_connected(m_session)) {
        for (auto it = m_forwardPortById.constBegin(); it != m_forwardPortById.constEnd(); ++it) {
            const QString address = m_forwardAddressById.value(it.key());
            ssh_channel_cancel_forward(m_session, address.toUtf8().constData(), it.value());
        }
    }
    m_forwardPortById.clear();
    m_forwardAddressById.clear();
    m_forwardByPort.clear();

    QMutexLocker lock(&m_tunnelMutex);
    m_tunnelOpens.clear();
    m_tunnelWrites.clear();
    m_tunnelCloses.clear();
    m_forwardRequests.clear();
    m_forwardCancels.clear();
}


void SshWorker::startMonitor()
{
    m_monitorChannel = ssh_channel_new(m_session);
    if (m_monitorChannel == nullptr)
        return;
    if (ssh_channel_open_session(m_monitorChannel) != SSH_OK) {
        ssh_channel_free(m_monitorChannel);
        m_monitorChannel = nullptr;
        return;
    }
    if (ssh_channel_request_exec(m_monitorChannel, kMonitorScript) != SSH_OK) {
        // 账号被限制成 sftp-only / 禁止 exec 时拿不到监控——静默失败，
        // 状态栏只是少一行数字，不影响连接本身。
        ssh_channel_free(m_monitorChannel);
        m_monitorChannel = nullptr;
        return;
    }
    m_monitorBuffer.clear();
}

void SshWorker::pumpMonitor()
{
    if (m_monitorChannel == nullptr)
        return;

    char buffer[16 * 1024];
    while (true) {
        const int n = ssh_channel_read_nonblocking(m_monitorChannel, buffer, sizeof(buffer), 0);
        if (n <= 0)
            break;
        m_monitorBuffer.append(buffer, n);
        if (m_monitorBuffer.size() > 256 * 1024) {
            // 远端吐了不认识的东西（比如某个 shell 的启动横幅刷屏）——丢掉
            // 重来，不让缓冲区无限涨。
            m_monitorBuffer.clear();
            break;
        }
    }

    while (true) {
        const int begin = m_monitorBuffer.indexOf(kMonitorBegin);
        const int end = m_monitorBuffer.indexOf(kMonitorEnd);
        if (begin < 0 || end < 0 || end < begin)
            break;
        const int from = begin + kMonitorBegin.size();
        const QByteArray block = m_monitorBuffer.mid(from, end - from);
        m_monitorBuffer.remove(0, end + kMonitorEnd.size());
        emit monitorSample(QString::fromUtf8(block));
    }

    if (ssh_channel_is_eof(m_monitorChannel) || !ssh_channel_is_open(m_monitorChannel))
        stopMonitor();
}

void SshWorker::stopMonitor()
{
    if (m_monitorChannel == nullptr)
        return;
    if (m_session != nullptr && ssh_is_connected(m_session) && ssh_channel_is_open(m_monitorChannel))
        ssh_channel_close(m_monitorChannel);
    ssh_channel_free(m_monitorChannel);
    m_monitorChannel = nullptr;
    m_monitorBuffer.clear();
}

void SshWorker::pumpLoop()
{
    QByteArray buffer(kReadBufferSize, Qt::Uninitialized);
    while (!m_stopRequested.load()) {
        if (ssh_channel_is_eof(m_channel) || !ssh_channel_is_open(m_channel))
            break;

        // 系统探测每轮顺手推一下——只做一次非阻塞读，探测没完成时几乎不花时间。
        pumpHostFactsProbe();
        pumpMonitor();

        // 先把待发的字节写出去。整块取走再写，不在持锁期间碰 libssh。
        QByteArray out;
        {
            QMutexLocker lock(&m_outMutex);
            out.swap(m_pendingOut);
        }
        if (!out.isEmpty())
            ssh_channel_write(m_channel, out.constData(), static_cast<uint32_t>(out.size()));

        if (m_resizePending.exchange(false))
            ssh_channel_change_pty_size(m_channel, m_pendingCols.load(), m_pendingRows.load());

        drainSftpRequests();
        // 端口转发：先处理 GUI 排进来的请求，再搬通道里的数据。
        drainTunnelRequests();
        pumpTunnels();
        pumpAgentForwarding();

        // 先用 poll 等一小会儿，有数据了再用**非阻塞**读取走。
        //
        // 不用 ssh_channel_read_timeout(..., 0)：libssh 的文档只说了 -1 是
        // 无限等待，**没说 0 是什么意思**。第一版就是这么写的（stdout 给
        // 100ms、stderr 给 0），结果收到第一批回显之后整个线程卡死——resize
        // 和后续数据全都出不来。不依赖未定义语义，用文档明确的两个 API。
        //
        // poll 只在 stdout 上等 kReadTimeoutMs，stderr 用 0 立刻返回：两路
        // 都等的话每轮循环最长要花两倍时间，而 stderr 基本总是空的。这个
        // 等待同时也是整个循环的节流——没数据时不会空转烧 CPU。
        //
        // stderr 也要读：远端往 stderr 写的东西(报错、sudo 提示)同样要显示
        // 在终端里，真实的 ssh 客户端也是把两路画到同一个屏幕上。
        // 有传输在跑的时候 stdout 也用 0 等待：那 100ms 是"没事干时别空转"的
        // 节流，可传输正跑着的时候恰恰有事干——照 100ms 等下去，每 150ms 才
        // 搬 50ms 的数据，吞吐直接掉到三分之一。
        const int pollMs = m_transferActive ? 0 : kReadTimeoutMs;
        for (int isStderr = 0; isStderr <= 1; ++isStderr) {
            const int available = ssh_channel_poll_timeout(m_channel, isStderr == 0 ? pollMs : 0, isStderr);
            if (available == SSH_ERROR)
                return;
            if (available == SSH_EOF)
                break;
            if (available <= 0)
                continue;
            const int n = ssh_channel_read_nonblocking(m_channel, buffer.data(),
                                                        static_cast<uint32_t>(kReadBufferSize), isStderr);
            if (n > 0)
                emit dataReceived(QByteArray(buffer.constData(), n));
            else if (n == SSH_ERROR)
                return;
        }
    }
}

bool SshWorker::ensureSftp()
{
    if (m_sftp != nullptr)
        return true;
    // sftp_new() 在**同一条 session** 上开第二个 channel——不重新连接、不重新
    // 认证。这是整个"终端 + 文件面板共用一条连接"方案的关键，可行性早就在
    // 真实 sshd 上验证过（见 ssh/sshworker.h 顶部）。
    m_sftp = sftp_new(m_session);
    if (m_sftp == nullptr) {
        emit sftpFailed(QStringLiteral("open"), tr("无法创建 SFTP 通道：%1").arg(sshError(m_session)));
        return false;
    }
    if (sftp_init(m_sftp) != SSH_OK) {
        emit sftpFailed(QStringLiteral("open"),
                         tr("SFTP 初始化失败：%1").arg(sshError(m_session)));
        sftp_free(m_sftp);
        m_sftp = nullptr;
        return false;
    }
    emit sftpReady(sftp_server_version(m_sftp));
    return true;
}

void SshWorker::drainSftpRequests()
{
    // GUI 线程只置"队列脏了"的标志，快照在这里发——读 m_sftpTasks /
    // m_transferActive 必须是 worker 线程。
    if (m_queueDirty.exchange(false))
        emitTransferQueue();
    if (m_clearTransferHistory.exchange(false)) {
        m_finishedTransfers.clear();
        emitTransferQueue();
    }

    if (m_cancelTransfers.exchange(false)) {
        // 三种时机都要覆盖，少一种就是"点了取消没反应"：
        //   a) 有一笔正在传 —— 中断它；
        //   b) 没有在传，但队列里还压着传输任务（取消恰好落在"排进队列"和
        //      "开始传"之间）—— 清掉它们，否则它们随后照样会跑完；
        //   c) 这一批已经跑完了 —— 什么都不用做，也不该发信号。
        // (b) 这一条最早漏掉了：清队列的动作藏在 abortTransferBatch() 里，而
        // 那时候 m_transferActive 和 m_transferBatch 都是 false，两个分支都
        // 不成立，取消被静默吞掉，文件照传不误。
        if (m_transferActive)
            finishTransfer(false, tr("已取消"), true); // 内部会 abortTransferBatch()
        else if (m_transferBatch || hasQueuedTransferTasks())
            abortTransferBatch(tr("已取消"));
    }

    // 正在传的那一笔优先——先把它推进一段，再回主循环伺候终端。
    if (m_transferActive) {
        if (advanceTransfer())
            return;
        // advanceTransfer() 返回 false 有两种情况：
        //   a) 这一笔真的结束了——它内部调过 finishTransfer()，m_transferActive
        //      已经变成 false，可以接着取下一笔；
        //   b) 它是因为收到取消/停止请求而**让出**——m_transferActive 还是 true，
        //      真正的收尾在下一轮开头那段 cancel 处理里做。
        // (b) 必须原地返回。往下走的话会看到一个空队列，然后把这一批报成
        // sftpTransferFinished(true)——用户点了取消，界面上却显示"传完了"。
        if (m_transferActive)
            return;
    }

    SftpTask task;
    {
        QMutexLocker lock(&m_sftpMutex);
        if (m_sftpTasks.isEmpty()) {
            if (m_transferBatch) {
                m_transferBatch = false;
                lock.unlock();
                // 先把队列更新到最终状态，再报"整批完成"：两条信号按发出顺序
                // 到达界面，收尾时队列不会还停在"传输中"。
                emitTransferQueue(true);
                emit sftpTransferFinished(true, QString());
            }
            return;
        }
        task = m_sftpTasks.takeFirst();
    }
    if (!ensureSftp())
        return;
    runTask(task);
}

void SshWorker::runTask(const SftpTask &task)
{
    const QByteArray p = task.path.toUtf8();
    switch (task.type) {
    case SftpTask::Type::List:
        break; // 下面那段原样保留
    case SftpTask::Type::Mkdir:
        // 已经存在不算错：展开上传目录时同一个目录可能被建两次，而且用户
        // 手动新建时"已存在"这条 SFTP 自己会报 SSH_FX_FILE_ALREADY_EXISTS。
        if (sftp_mkdir(m_sftp, p.constData(), 0755) != SSH_OK
            && sftp_get_error(m_sftp) != SSH_FX_FILE_ALREADY_EXISTS) {
            emit sftpFailed(QStringLiteral("mkdir"),
                             tr("新建目录 %1 失败：%2").arg(task.path, sshError(m_session)));
        } else {
            emit sftpOperationDone(QStringLiteral("mkdir"), parentDir(task.path));
        }
        return;
    case SftpTask::Type::CreateFile: {
        sftp_file f = sftp_open(m_sftp, p.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (f == nullptr) {
            emit sftpFailed(QStringLiteral("create"),
                             tr("新建文件 %1 失败：%2").arg(task.path, sshError(m_session)));
        } else {
            sftp_close(f);
            emit sftpOperationDone(QStringLiteral("create"), parentDir(task.path));
        }
        return;
    }
    case SftpTask::Type::Rename: {
        const QByteArray to = task.other.toUtf8();
        if (sftp_rename(m_sftp, p.constData(), to.constData()) != SSH_OK) {
            emit sftpFailed(QStringLiteral("rename"),
                             tr("重命名 %1 失败：%2").arg(task.path, sshError(m_session)));
        } else {
            emit sftpOperationDone(QStringLiteral("rename"), parentDir(task.path));
        }
        return;
    }
    case SftpTask::Type::Unlink:
        if (sftp_unlink(m_sftp, p.constData()) != SSH_OK) {
            emit sftpFailed(QStringLiteral("delete"),
                             tr("删除 %1 失败：%2").arg(task.path, sshError(m_session)));
        } else {
            emit sftpOperationDone(QStringLiteral("delete"), parentDir(task.path));
        }
        return;
    case SftpTask::Type::Rmdir:
        if (sftp_rmdir(m_sftp, p.constData()) != SSH_OK) {
            emit sftpFailed(QStringLiteral("delete"),
                             tr("删除目录 %1 失败：%2").arg(task.path, sshError(m_session)));
        } else {
            emit sftpOperationDone(QStringLiteral("delete"), parentDir(task.path));
        }
        return;
    case SftpTask::Type::RemoveTree:
        expandRemoveTree(task.path);
        return;
    case SftpTask::Type::DownloadTree:
        expandDownloadTree(task.path, task.other);
        return;
    case SftpTask::Type::UploadTree:
        expandUploadTree(task.path, task.other);
        return;
    case SftpTask::Type::Upload:
    case SftpTask::Type::Download:
        // 新一批传输开始，上一批的完成记录让位。放在这里而不是入队时：入队
        // 发生在 GUI 线程，碰 m_finishedTransfers 是数据竞争。
        if (!m_transferBatch) {
            m_finishedTransfers.clear();
            m_batchDone = 0;
            m_batchFailed = 0;
            // 顺手清掉过期/源文件已经不在的续传记录，账本不会无限长大。
            m_resumeJournal.prune(30, QDateTime::currentMSecsSinceEpoch());
        }
        m_transferBatch = true;
        if (!startTransfer(task)) {
            // 具体原因 startTransfer() 已经用 sftpFailed 报过了。这里要做的是
            // **终结整批**：不这么做的话队列一空就会走到下面那条"跑完了"的
            // 路径，发出 sftpTransferFinished(true)，界面上看起来是成功。
            // 失败的那一笔也要进历史，否则"0 项里 0 项失败"什么也说明不了。
            SftpTransferItem failed;
            failed.id = task.itemId;
            failed.upload = task.type == SftpTask::Type::Upload;
            failed.remotePath = failed.upload ? task.other : task.path;
            failed.name = failed.remotePath.section(QLatin1Char('/'), -1);
            failed.total = task.sizeHint;
            failed.state = SftpTransferItem::State::Failed;
            appendFinishedTransfer(failed);
            abortTransferBatch(tr("失败"));
        }
        return;
    }

    // ── List ──
    {
        const QString &path = task.path;
        QString resolved;
        QVector<SftpEntry> entries;
        if (!readRemoteDir(path, &entries, &resolved, QStringLiteral("list")))
            return;
        emit sftpListed(path, resolved, entries);
    }
}

// 列一层远端目录。展开递归任务和面板的"列目录"共用这一段——两份实现迟早会
// 在"要不要跳过 . 和 .."这种细节上分叉。
bool SshWorker::readRemoteDir(const QString &path, QVector<SftpEntry> *entries, QString *resolved,
                              const QString &operation)
{
    const QByteArray p = path.toUtf8();
    if (resolved != nullptr) {
        // 先问服务端这个路径的绝对形式。"." / 相对路径 / 带 .. 的路径 / 家目录
        // 是符号链接，这些都只有服务端说了算，客户端猜不出来。失败就退回原样，
        // 不因为规范化不成功就整个列目录失败。
        *resolved = path;
        if (char *canonical = sftp_canonicalize_path(m_sftp, p.constData())) {
            *resolved = QString::fromUtf8(canonical);
            ssh_string_free_char(canonical);
        }
    }
    sftp_dir dir = sftp_opendir(m_sftp, p.constData());
    if (dir == nullptr) {
        emit sftpFailed(operation, tr("打不开目录 %1：%2").arg(path, sshError(m_session)));
        return false;
    }
    while (sftp_attributes attrs = sftp_readdir(m_sftp, dir)) {
        // "." 和 ".." 不进列表——面包屑和树自己表达层级，列表里再放这两项
        // 只会让用户误点；递归展开时更是会无限打转。
        const QString name = QString::fromUtf8(attrs->name);
        if (name == QStringLiteral(".") || name == QStringLiteral("..")) {
            sftp_attributes_free(attrs);
            continue;
        }
        SftpEntry e;
        e.name = name;
        e.isDir = attrs->type == SSH_FILEXFER_TYPE_DIRECTORY;
        e.isLink = attrs->type == SSH_FILEXFER_TYPE_SYMLINK;
        e.size = attrs->size;
        if (attrs->mtime != 0)
            e.modified = QDateTime::fromSecsSinceEpoch(attrs->mtime);
        if (attrs->permissions != 0) {
            // sftp_attributes 里有现成的 longname（ls -l 那种整行），但它的
            // 格式由服务端决定、不保证稳定；权限位自己按 POSIX 位拼，跨服务端
            // 一致。
            static const char *kBits = "rwxrwxrwx";
            QString perm;
            for (int i = 0; i < 9; ++i)
                perm += (attrs->permissions & (1 << (8 - i))) ? QLatin1Char(kBits[i]) : QLatin1Char('-');
            e.permissions = perm;
        }
        entries->append(e);
        sftp_attributes_free(attrs);
    }
    sftp_closedir(dir);
    return true;
}

void SshWorker::expandRemoveTree(const QString &path)
{
    QVector<SftpEntry> entries;
    if (!readRemoteDir(path, &entries, nullptr, QStringLiteral("delete")))
        return;
    // 子项排在自己的 rmdir 前面——SFTP 的 rmdir 只能删空目录。符号链接按
    // **文件**删（unlink），不跟进去：跟进去等于顺着链接把别处的东西也删了。
    QVector<SftpTask> tasks;
    for (const SftpEntry &e : entries) {
        const QString child = joinRemote(path, e.name);
        tasks.append({(e.isDir && !e.isLink) ? SftpTask::Type::RemoveTree : SftpTask::Type::Unlink, child,
                      QString()});
    }
    tasks.append({SftpTask::Type::Rmdir, path, QString()});
    enqueueFront(tasks);
}

void SshWorker::expandDownloadTree(const QString &remoteDir, const QString &localDir)
{
    if (!QDir().mkpath(localDir)) {
        emit sftpFailed(QStringLiteral("download"), tr("建不了本地目录 %1").arg(localDir));
        return;
    }
    QVector<SftpEntry> entries;
    if (!readRemoteDir(remoteDir, &entries, nullptr, QStringLiteral("download")))
        return;
    QVector<SftpTask> tasks;
    for (const SftpEntry &e : entries) {
        // 符号链接按它指向的内容当普通文件下载（sftp_open 会跟随），不试图在
        // 本地重建链接——重建出来多半指向一个本地不存在的路径。
        SftpTask task;
        task.type = (e.isDir && !e.isLink) ? SftpTask::Type::DownloadTree : SftpTask::Type::Download;
        task.path = joinRemote(remoteDir, e.name);
        task.other = QDir(localDir).filePath(e.name);
        if (task.type == SftpTask::Type::Download)
            task.itemId = m_nextTransferItemId.fetch_add(1);
        tasks.append(task);
    }
    enqueueFront(tasks);
    // 展开出来的文件要立刻进队列显示：等下一轮 pump 发快照的话，面板会在
    // "还没展开"和"开始传第一个文件"之间空一下。
    emitTransferQueue(true);
}

void SshWorker::expandUploadTree(const QString &localDir, const QString &remoteDir)
{
    const QByteArray p = remoteDir.toUtf8();
    if (sftp_mkdir(m_sftp, p.constData(), 0755) != SSH_OK
        && sftp_get_error(m_sftp) != SSH_FX_FILE_ALREADY_EXISTS) {
        emit sftpFailed(QStringLiteral("upload"),
                         tr("建不了远端目录 %1：%2").arg(remoteDir, sshError(m_session)));
        return;
    }
    QVector<SftpTask> tasks;
    const QFileInfoList children =
        QDir(localDir).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &info : children) {
        SftpTask task;
        task.type = info.isDir() ? SftpTask::Type::UploadTree : SftpTask::Type::Upload;
        task.path = info.absoluteFilePath();
        task.other = joinRemote(remoteDir, info.fileName());
        if (task.type == SftpTask::Type::Upload) {
            task.itemId = m_nextTransferItemId.fetch_add(1);
            task.sizeHint = static_cast<quint64>(qMax<qint64>(0, info.size()));
        }
        tasks.append(task);
    }
    enqueueFront(tasks);
    emitTransferQueue(true);
}

bool SshWorker::startTransfer(const SftpTask &task)
{
    const bool upload = task.type == SftpTask::Type::Upload;
    const QString localPath = upload ? task.path : task.other;
    const QString remotePath = upload ? task.other : task.path;

    m_transfer = ActiveTransfer{};
    m_transfer.upload = upload;
    m_transfer.itemId = task.itemId;
    m_transfer.tag = task.tag;
    m_transfer.remotePath = remotePath;
    m_transfer.localPath = localPath;
    m_transfer.name = remotePath.section(QLatin1Char('/'), -1);
    m_transfer.expectedRemoteMtimeSec = task.expectedRemoteMtimeSec;
    m_transfer.local = new QFile(localPath);

    // 失败收尾统一走这里：句柄/本地文件都要关掉，而且**必须发
    // sftpTransferCompleted(false)**——编辑回传靠它把"这笔没成"告诉面板，
    // 只发 sftpFailed 的话面板认不出失败的是哪个 tag。
    auto failStart = [this, upload, &remotePath, &localPath, &task](const QString &operation,
                                                                   const QString &message) {
        emit sftpFailed(operation, message);
        emit sftpTransferCompleted(false, upload, remotePath, localPath, task.tag, message, 0);
        if (m_transfer.remote != nullptr) {
            sftp_close(m_transfer.remote);
            m_transfer.remote = nullptr;
        }
        if (m_transfer.local != nullptr) {
            m_transfer.local->close();
            delete m_transfer.local;
            m_transfer.local = nullptr;
        }
        return false;
    };

    const QByteArray rp = remotePath.toUtf8();
    if (upload) {
        if (!m_transfer.local->open(QIODevice::ReadOnly)) {
            return failStart(QStringLiteral("upload"),
                             tr("打不开本地文件 %1：%2").arg(localPath, m_transfer.local->errorString()));
        }
        m_transfer.total = static_cast<quint64>(m_transfer.local->size());
        const QFileInfo localInfo(localPath);
        const qint64 sourceMtimeSec = localInfo.lastModified().toSecsSinceEpoch();
        m_transfer.sourceSize = m_transfer.total;
        m_transfer.sourceMtimeSec = sourceMtimeSec;

        quint64 remoteSize = 0;
        qint64 remoteMtimeSec = 0;
        bool remoteExists = false;

        // 编辑回传的并发保护：编辑期间远端被别人改过，就拿旧副本盖掉了别人的
        // 修改——这种覆盖不可逆，宁可直接失败并说清楚。
        if (m_transfer.expectedRemoteMtimeSec > 0) {
            remoteExists = statRemoteFile(remotePath, &remoteSize, &remoteMtimeSec);
            if (!remoteExists)
                return failStart(QStringLiteral("upload"),
                                 tr("远端文件 %1 已经不存在了，没有回传。").arg(remotePath));
            if (remoteMtimeSec != m_transfer.expectedRemoteMtimeSec)
                return failStart(QStringLiteral("upload"),
                                 tr("远端文件 %1 在编辑期间被修改过，没有覆盖。重新打开编辑可以拿到最新内容。")
                                     .arg(remotePath));
        }

        // 断点续传只认账本里记录过的那次中断（见 sftpresumejournal.h）：
        // 源文件的 size+mtime 没变才承认远端那截是同一个源的合法前缀。普通
        // 覆盖上传没有账本记录，走的还是截断重传。
        //
        // 先拿 targetSize=0 问一次，只有**账本里真有记录**才去 stat 目标端：
        // 每笔上传都多一次网络往返，传几千个文件时这个开销不小。
        quint64 offset = 0;
        if (m_resumeJournal.resumable(true, localPath, remotePath, m_transfer.total, sourceMtimeSec,
                                      0, &offset)) {
            if (!remoteExists)
                remoteExists = statRemoteFile(remotePath, &remoteSize, &remoteMtimeSec);
            if (remoteExists && remoteSize > offset)
                offset = qMin(remoteSize, m_transfer.total);
            m_transfer.remote = sftp_open(m_sftp, rp.constData(), O_WRONLY | O_CREAT, 0644);
            if (m_transfer.remote == nullptr)
                return failStart(QStringLiteral("upload"),
                                 tr("打不开远端文件 %1（续传）：%2").arg(remotePath, sshError(m_session)));
            if (sftp_seek64(m_transfer.remote, offset) != SSH_OK)
                return failStart(QStringLiteral("upload"),
                                 tr("无法定位到远端文件 %1 的第 %2 字节（续传）：%3")
                                     .arg(remotePath)
                                     .arg(offset)
                                     .arg(sshError(m_session)));
            if (!m_transfer.local->seek(static_cast<qint64>(offset)))
                return failStart(QStringLiteral("upload"),
                                 tr("无法定位到本地文件 %1 的第 %2 字节（续传）。")
                                     .arg(localPath)
                                     .arg(offset));
            m_transfer.done = offset;
            m_transfer.resumedFrom = offset;
        } else {
            // 截断已有内容：不截断的话覆盖一个更小的文件会留下旧文件的尾巴，
            // 比重传一次糟糕得多。
            m_transfer.remote = sftp_open(m_sftp, rp.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (m_transfer.remote == nullptr)
                return failStart(QStringLiteral("upload"),
                                 tr("打不开远端文件 %1：%2").arg(remotePath, sshError(m_session)));
        }

        // 一开始就记账：硬杀/断电时来不及走收尾，但账本里有源身份，下次可以
        // 用目标端现有大小接着传。partialBytes 记当前偏移（续传时不是 0）。
        m_transfer.journalStarted = true;
        m_resumeJournal.begin(true, localPath, remotePath, m_transfer.total, sourceMtimeSec,
                              m_transfer.done, QDateTime::currentMSecsSinceEpoch());
    } else {
        quint64 remoteSize = 0;
        qint64 remoteMtimeSec = 0;
        if (!statRemoteFile(remotePath, &remoteSize, &remoteMtimeSec))
            return failStart(QStringLiteral("download"),
                             tr("读不到远端文件 %1：%2").arg(remotePath, sshError(m_session)));
        m_transfer.total = remoteSize;
        m_transfer.remoteMtimeSec = remoteMtimeSec;
        m_transfer.sourceSize = remoteSize;
        m_transfer.sourceMtimeSec = remoteMtimeSec;

        QDir().mkpath(QFileInfo(localPath).absolutePath());
        const QFileInfo localInfo(localPath);
        const quint64 localSize =
            localInfo.exists() ? static_cast<quint64>(qMax<qint64>(0, localInfo.size())) : 0;

        quint64 offset = 0;
        const bool resume = m_resumeJournal.resumable(false, localPath, remotePath, remoteSize,
                                                      remoteMtimeSec, localSize, &offset);
        m_transfer.remote = sftp_open(m_sftp, rp.constData(), O_RDONLY, 0);
        if (m_transfer.remote == nullptr)
            return failStart(QStringLiteral("download"),
                             tr("打不开远端文件 %1：%2").arg(remotePath, sshError(m_session)));

        if (resume) {
            if (sftp_seek64(m_transfer.remote, offset) != SSH_OK)
                return failStart(QStringLiteral("download"),
                                 tr("无法定位到远端文件 %1 的第 %2 字节（续传）：%3")
                                     .arg(remotePath)
                                     .arg(offset)
                                     .arg(sshError(m_session)));
            if (!m_transfer.local->open(QIODevice::ReadWrite))
                return failStart(QStringLiteral("download"),
                                 tr("写不了本地文件 %1（续传）：%2")
                                     .arg(localPath, m_transfer.local->errorString()));
            if (!m_transfer.local->seek(static_cast<qint64>(offset)))
                return failStart(QStringLiteral("download"),
                                 tr("无法定位到本地文件 %1 的第 %2 字节（续传）。")
                                     .arg(localPath)
                                     .arg(offset));
            m_transfer.done = offset;
            m_transfer.resumedFrom = offset;
        } else {
            if (!m_transfer.local->open(QIODevice::WriteOnly | QIODevice::Truncate))
                return failStart(QStringLiteral("download"),
                                 tr("写不了本地文件 %1：%2")
                                     .arg(localPath, m_transfer.local->errorString()));
        }

        m_transfer.journalStarted = true;
        m_resumeJournal.begin(false, localPath, remotePath, remoteSize, remoteMtimeSec, m_transfer.done,
                              QDateTime::currentMSecsSinceEpoch());
    }

    m_transfer.clock.start();
    m_transferActive = true;
    emit sftpTransferProgress(upload, m_transfer.name, m_transfer.done, m_transfer.total, 0.0,
                              queueSize(), m_transfer.itemId);
    return true;
}

bool SshWorker::statRemoteFile(const QString &path, quint64 *size, qint64 *mtimeSec)
{
    if (m_sftp == nullptr)
        return false;
    const QByteArray p = path.toUtf8();
    sftp_attributes attrs = sftp_stat(m_sftp, p.constData());
    if (attrs == nullptr)
        return false;
    if (size != nullptr)
        *size = attrs->size;
    if (mtimeSec != nullptr) {
        // mtime64 是 libssh 新加的字段，老服务端只给 32 位 mtime；两个都看
        // 一眼，跟 sftp 自己的实现保持一致。
        *mtimeSec = attrs->mtime64 != 0 ? static_cast<qint64>(attrs->mtime64)
                                        : static_cast<qint64>(attrs->mtime);
    }
    sftp_attributes_free(attrs);
    return true;
}

bool SshWorker::advanceTransfer()
{
    QElapsedTimer budget;
    budget.start();
    QByteArray buffer(kTransferChunk, Qt::Uninitialized);

    while (budget.elapsed() < kTransferBudgetMs) {
        if (m_stopRequested.load() || m_cancelTransfers.load()) {
            // 取消的实际处理在 drainSftpRequests() 开头，这里只是尽快让出去。
            return false;
        }
        if (m_transfer.upload) {
            const qint64 got = m_transfer.local->read(buffer.data(), kTransferChunk);
            if (got < 0) {
                finishTransfer(false, tr("读本地文件失败：%1").arg(m_transfer.local->errorString()));
                return false;
            }
            if (got == 0) {
                finishTransfer(true, QString());
                return false;
            }
            // sftp_write 内部会按协议最大包长切分并逐包等回应，所以这里的块
            // 大小只影响系统调用次数，不影响协议行为。
            const ssize_t wrote = sftp_write(m_transfer.remote, buffer.constData(), static_cast<size_t>(got));
            if (wrote < 0 || wrote != got) {
                finishTransfer(false, tr("写远端文件失败：%1").arg(sshError(m_session)));
                return false;
            }
            m_transfer.done += static_cast<quint64>(wrote);
        } else {
            const ssize_t got = sftp_read(m_transfer.remote, buffer.data(), kTransferChunk);
            if (got < 0) {
                finishTransfer(false, tr("读远端文件失败：%1").arg(sshError(m_session)));
                return false;
            }
            if (got == 0) {
                finishTransfer(true, QString());
                return false;
            }
            if (m_transfer.local->write(buffer.constData(), got) != got) {
                finishTransfer(false, tr("写本地文件失败：%1").arg(m_transfer.local->errorString()));
                return false;
            }
            m_transfer.done += static_cast<quint64>(got);
        }

        const qint64 now = m_transfer.clock.elapsed();
        if (m_transfer.lastReportMs < 0 || now - m_transfer.lastReportMs >= kProgressIntervalMs) {
            m_transfer.lastReportMs = now;
            const double speed = now > 0 ? static_cast<double>(m_transfer.done) * 1000.0 / static_cast<double>(now)
                                          : 0.0;
            emit sftpTransferProgress(m_transfer.upload, m_transfer.name, m_transfer.done, m_transfer.total, speed,
                                      queueSize(), m_transfer.itemId);
        }
    }
    return true;
}

bool SshWorker::isTransferTask(const SftpTask &task)
{
    return task.type == SftpTask::Type::Upload || task.type == SftpTask::Type::UploadTree
           || task.type == SftpTask::Type::Download || task.type == SftpTask::Type::DownloadTree;
}

QVector<SshWorker::SftpTask> SshWorker::takeQueuedTransferTasks()
{
    QVector<SftpTask> dropped;
    QMutexLocker lock(&m_sftpMutex);
    // 只清传输任务：用户点的"取消传输"不该把刚点的刷新/新建也一起吞掉。
    for (auto it = m_sftpTasks.begin(); it != m_sftpTasks.end();) {
        if (isTransferTask(*it)) {
            dropped.append(*it);
            it = m_sftpTasks.erase(it);
        } else {
            ++it;
        }
    }
    return dropped;
}

bool SshWorker::hasQueuedTransferTasks()
{
    QMutexLocker lock(&m_sftpMutex);
    for (const SftpTask &task : m_sftpTasks) {
        if (isTransferTask(task))
            return true;
    }
    return false;
}

void SshWorker::appendFinishedTransfer(const SftpTransferItem &item)
{
    if (item.state == SftpTransferItem::State::Done)
        ++m_batchDone;
    else
        ++m_batchFailed;
    m_finishedTransfers.append(item);
    // 传一个几万文件的目录之后，没必要把每个文件名都留在内存里。最近 200
    // 项足够让用户看清"刚才那批干了什么"。
    while (m_finishedTransfers.size() > kFinishedHistoryLimit)
        m_finishedTransfers.removeFirst();
}

void SshWorker::emitTransferQueue(bool force)
{
    // 节流：一秒钟发十份已经足够让界面跟上；期间的变化在下一轮 pump 里补。
    if (!force && m_lastQueueEmit.isValid() && m_lastQueueEmit.elapsed() < 100) {
        m_queueDirty = true;
        return;
    }
    m_lastQueueEmit.restart();

    SftpTransferQueue snapshot;
    if (m_transferActive) {
        SftpTransferItem item;
        item.id = m_transfer.itemId;
        item.name = m_transfer.name;
        item.remotePath = m_transfer.remotePath;
        item.upload = m_transfer.upload;
        item.done = m_transfer.done;
        item.total = m_transfer.total;
        item.resumedFrom = m_transfer.resumedFrom;
        item.state = SftpTransferItem::State::Active;
        snapshot.items.append(item);
        ++snapshot.remaining;
    }
    {
        QMutexLocker lock(&m_sftpMutex);
        int queuedShown = 0;
        for (const SftpTask &task : m_sftpTasks) {
            if (task.type != SftpTask::Type::Upload && task.type != SftpTask::Type::Download)
                continue;
            ++snapshot.remaining;
            // 只把前 kMaxQueuedRows 个排队项发给界面。剩下的用 remaining
            // 计数表达——一个几万文件的目录不能真的往 QTreeWidget 里塞几万行。
            if (queuedShown >= kMaxQueuedRows)
                continue;
            ++queuedShown;
            SftpTransferItem item;
            item.id = task.itemId;
            item.upload = task.type == SftpTask::Type::Upload;
            item.remotePath = item.upload ? task.other : task.path;
            item.name = item.remotePath.section(QLatin1Char('/'), -1);
            item.total = task.sizeHint;
            item.state = SftpTransferItem::State::Queued;
            snapshot.items.append(item);
        }
    }
    // 已完成的排在最后：正在传的在最上面，刚传完的往下沉，跟下载管理器一样。
    snapshot.items += m_finishedTransfers;
    snapshot.done = m_batchDone;
    snapshot.failed = m_batchFailed;
    emit sftpTransferQueue(snapshot);
}

void SshWorker::abortTransferBatch(const QString &message)
{
    const QVector<SftpTask> dropped = takeQueuedTransferTasks();
    for (const SftpTask &task : dropped) {
        // 目录展开任务本身（itemId == 0）不在列表里显示，只清掉。
        if (task.itemId == 0)
            continue;
        SftpTransferItem item;
        item.id = task.itemId;
        item.upload = task.type == SftpTask::Type::Upload;
        item.remotePath = item.upload ? task.other : task.path;
        item.name = item.remotePath.section(QLatin1Char('/'), -1);
        item.total = task.sizeHint;
        item.state = SftpTransferItem::State::Cancelled;
        appendFinishedTransfer(item);
    }
    m_transferBatch = false;
    emitTransferQueue(true);
    emit sftpTransferFinished(false, message);
}

void SshWorker::finishTransfer(bool ok, const QString &message, bool cancelled)
{
    // 先把这一笔的现场记下来：下面关句柄/清状态之后还要用它拼信号和记账。
    const bool upload = m_transfer.upload;
    const int itemId = m_transfer.itemId;
    const QString tag = m_transfer.tag;
    const QString name = m_transfer.name;
    const QString remotePath = m_transfer.remotePath;
    const QString localPath = m_transfer.localPath;
    const quint64 done = m_transfer.done;
    const quint64 total = m_transfer.total;
    const quint64 resumedFrom = m_transfer.resumedFrom;
    const quint64 sourceSize = m_transfer.sourceSize;
    const qint64 sourceMtimeSec = m_transfer.sourceMtimeSec;
    const bool journalStarted = m_transfer.journalStarted;
    qint64 remoteMtimeSec = m_transfer.remoteMtimeSec;

    if (m_transfer.remote != nullptr) {
        sftp_close(m_transfer.remote);
        m_transfer.remote = nullptr;
    }
    if (m_transfer.local != nullptr) {
        m_transfer.local->close();
        delete m_transfer.local;
        m_transfer.local = nullptr;
    }
    m_transferActive = false;

    // 账本：成功就删记录；失败/中断把已经写好的字节数记下来，下次同一份源
    // 文件再传时可以接着走。
    if (journalStarted) {
        if (ok)
            m_resumeJournal.finish(upload, localPath, remotePath);
        else
            m_resumeJournal.begin(upload, localPath, remotePath, sourceSize, sourceMtimeSec, done,
                                  QDateTime::currentMSecsSinceEpoch());
    }

    // 编辑回传成功后远端 mtime 会变，要把新值回给面板，否则下一次保存会拿
    // 一个过期的基准去比对，误报"被别人改过"。
    if (ok && upload && m_transfer.expectedRemoteMtimeSec > 0) {
        quint64 ignoredSize = 0;
        qint64 newMtime = 0;
        if (statRemoteFile(remotePath, &ignoredSize, &newMtime))
            remoteMtimeSec = newMtime;
    }

    SftpTransferItem item;
    item.id = itemId;
    item.name = name;
    item.remotePath = remotePath;
    item.upload = upload;
    item.done = ok ? total : done;
    item.total = total;
    item.resumedFrom = resumedFrom;
    item.state = ok ? SftpTransferItem::State::Done
                    : (cancelled ? SftpTransferItem::State::Cancelled : SftpTransferItem::State::Failed);
    appendFinishedTransfer(item);

    emit sftpTransferCompleted(ok, upload, remotePath, localPath, tag, ok ? QString() : message,
                               remoteMtimeSec);

    if (!ok) {
        // 失败/取消：整批停掉，剩下的任务清空。继续传下一个文件只会让用户
        // 面对一串同样的失败。
        abortTransferBatch(message);
        return;
    }
    emit sftpTransferProgress(upload, name, done, total, 0.0, queueSize(), itemId);
    emit sftpOperationDone(upload ? QStringLiteral("upload") : QStringLiteral("download"),
                           upload ? parentDir(remotePath) : QString());
    emitTransferQueue();
}

bool SshWorker::setupAgentForwarding(QString *error)
{
    if (m_session == nullptr) {
        *error = tr("SSH 会话尚未建立");
        return false;
    }
    ssh_callbacks_init(&m_agentCallbacks);
    m_agentCallbacks.userdata = this;
    m_agentCallbacks.channel_open_request_auth_agent_function = &SshWorker::handleAgentChannel;
    if (ssh_set_callbacks(m_session, &m_agentCallbacks) != SSH_OK) {
        *error = tr("注册 SSH agent 转发回调失败：%1").arg(sshError(m_session));
        return false;
    }
    return true;
}

ssh_channel SshWorker::handleAgentChannel(ssh_session session, void *userdata)
{
#ifndef Q_OS_WIN
    auto *worker = static_cast<SshWorker *>(userdata);
    if (worker == nullptr)
        return nullptr;
    const QByteArray path = qgetenv("SSH_AUTH_SOCK");
    if (path.isEmpty()) {
        qWarning() << "[sshworker] 远端请求 agent 通道，但本机 SSH_AUTH_SOCK 未设置";
        return nullptr;
    }
    ssh_channel channel = ssh_channel_new(session);
    if (channel == nullptr)
        return nullptr;
    const int fd = connectAgentSocket(path);
    if (fd < 0) {
        ssh_channel_free(channel);
        return nullptr;
    }
    ssh_channel_set_blocking(channel, 0);
    auto *state = new SshWorker::AgentChannel;
    state->channel = channel;
    state->agentFd = fd;
    worker->m_agentChannels.append(state);
    qInfo() << "[sshworker] 已建立 agent 转发通道";
    return channel;
#else
    Q_UNUSED(session);
    Q_UNUSED(userdata);
    return nullptr;
#endif
}

void SshWorker::pumpAgentForwarding()
{
#ifndef Q_OS_WIN
    if (m_agentChannels.isEmpty())
        return;
    char buffer[64 * 1024];
#ifdef MSG_NOSIGNAL
    constexpr int kSendFlags = MSG_NOSIGNAL;
#else
    constexpr int kSendFlags = 0;
#endif
    for (int i = m_agentChannels.size() - 1; i >= 0; --i) {
        AgentChannel *statePtr = m_agentChannels.at(i);
        if (statePtr == nullptr)
            continue;
        AgentChannel &state = *statePtr;
        bool broken = false;

        // 远端 → 本机 agent
        while (!broken) {
            const int n = ssh_channel_read_nonblocking(state.channel, buffer, sizeof(buffer), 0);
            if (n > 0) {
                state.toAgent.append(buffer, n);
            } else if (n == SSH_ERROR) {
                broken = true;
            } else {
                break;
            }
        }
        while (!broken && !state.toAgent.isEmpty()) {
            const ssize_t n = ::send(state.agentFd, state.toAgent.constData(),
                                      static_cast<size_t>(state.toAgent.size()), kSendFlags);
            if (n > 0) {
                state.toAgent.remove(0, static_cast<int>(n));
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                break;
            } else {
                broken = true;
            }
        }

        // 本机 agent → 远端
        while (!broken) {
            const ssize_t n = ::recv(state.agentFd, buffer, sizeof(buffer), 0);
            if (n > 0) {
                state.toRemote.append(buffer, static_cast<int>(n));
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                break;
            } else {
                // 0 = agent 关闭；错误也按关闭处理。远端还在等响应时必须
                // 把 channel 收掉，否则会挂到超时。
                state.agentClosed = true;
                break;
            }
        }
        while (!broken && !state.toRemote.isEmpty()) {
            const int n = ssh_channel_write(state.channel, state.toRemote.constData(),
                                            static_cast<uint32_t>(state.toRemote.size()));
            if (n > 0) {
                state.toRemote.remove(0, n);
            } else if (n == SSH_ERROR) {
                broken = true;
            } else {
                break;
            }
        }

        const bool remoteEof = ssh_channel_is_eof(state.channel) || !ssh_channel_is_open(state.channel);
        if (broken || (remoteEof && state.toAgent.isEmpty())
            || (state.agentClosed && state.toRemote.isEmpty())) {
            if (ssh_channel_is_open(state.channel))
                ssh_channel_close(state.channel);
            ssh_channel_free(state.channel);
            ::close(state.agentFd);
            delete statePtr;
            m_agentChannels.removeAt(i);
        }
    }
#endif
}

void SshWorker::closeAgentChannels()
{
#ifndef Q_OS_WIN
    for (AgentChannel *state : m_agentChannels) {
        if (state == nullptr)
            continue;
        if (state->channel != nullptr) {
            if (ssh_channel_is_open(state->channel))
                ssh_channel_close(state->channel);
            ssh_channel_free(state->channel);
        }
        if (state->agentFd >= 0)
            ::close(state->agentFd);
        delete state;
    }
    m_agentChannels.clear();
#endif
}

void SshWorker::closeSession()
{
    // 线程停止时可能正好有一笔传输在半路上——句柄要收掉。sftp_close() 必须
    // 在 sftp_free() 之前，而且都只能在这个线程上做。
    if (m_transferActive)
        finishTransfer(false, tr("已中断"), true);
    if (m_sftp != nullptr) {
        sftp_free(m_sftp);
        m_sftp = nullptr;
    }
    // 端口转发通道和远端监听都在这条连接上，断开前一起收掉。
    closeAllTunnels();
    stopMonitor();
    // 探测通道可能还没跑完（用户在连接后几秒内就关了 tab）。不 close 直接
    // free 也不会崩，但会在服务端留一个半开的会话通道，所以能关就关一下。
    if (m_probeChannel != nullptr) {
        if (ssh_channel_is_open(m_probeChannel))
            ssh_channel_close(m_probeChannel);
        ssh_channel_free(m_probeChannel);
        m_probeChannel = nullptr;
    }
    m_probeDone = true;
    closeAgentChannels();
    if (m_channel != nullptr) {
        if (ssh_channel_is_open(m_channel))
            ssh_channel_close(m_channel);
        ssh_channel_free(m_channel);
        m_channel = nullptr;
    }
    if (m_session != nullptr) {
        ssh_disconnect(m_session);
        ssh_free(m_session);
        m_session = nullptr;
    }
}
