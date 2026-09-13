#include "ssh/sshworker.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QThread>

#include "core/proxydialer.h"

#include <libssh/callbacks.h>
#include <libssh/libssh.h>
#include <libssh/sftp.h>

// sftp_open() 的 accesstype 用的就是 POSIX 的 O_* 标志。Windows 上这些在
// <fcntl.h> 里同样有（MSVC 的 CRT 提供 _O_* 并 #define 了不带下划线的别名），
// 所以这个 include 不是 Unix 专属的。
#include <fcntl.h>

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

void SshWorker::requestSftpUpload(const QString &localPath, const QString &remoteDir, bool isDir)
{
    const QString target = remoteDir.endsWith(QLatin1Char('/'))
                               ? remoteDir + QFileInfo(localPath).fileName()
                               : remoteDir + QLatin1Char('/') + QFileInfo(localPath).fileName();
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({isDir ? SftpTask::Type::UploadTree : SftpTask::Type::Upload, localPath, target});
    m_cancelTransfers = false;
}

void SshWorker::requestSftpDownload(const QString &remotePath, const QString &localDir, bool isDir)
{
    const QString name = remotePath.section(QLatin1Char('/'), -1);
    QMutexLocker lock(&m_sftpMutex);
    m_sftpTasks.append({isDir ? SftpTask::Type::DownloadTree : SftpTask::Type::Download, remotePath,
                        QDir(localDir).filePath(name)});
    m_cancelTransfers = false;
}

void SshWorker::cancelSftpTransfers()
{
    // 只置标志，实际清队列/关句柄都在工作线程里做——sftp_file 句柄和 libssh
    // session 只能在那个线程上碰。
    m_cancelTransfers = true;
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

void SshWorker::run()
{
    QString error;
    if (!doConnect(&error) || !verifyHostKey(&error) || !authenticate(&error) || !openShell(&error)) {
        closeSession();
        if (!m_stopRequested)
            emit errorOccurred(error);
        emit disconnected();
        return;
    }

    emit connected();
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
    // 跟主 session 同样的顺序：先公钥（包括下面显式加进去的那把），再密码。
    // 显式导入指定的私钥并用它认证。
    //
    // **不能只靠 ssh_options_set(SSH_OPTIONS_ADD_IDENTITY) + publickey_auto。**
    // 这个回调拿到的 session 已经连上了，identity 列表在那之前就定下来了，
    // 这时候再 ADD_IDENTITY 不生效——实测 publickey_auto 返回 SSH_AUTH_DENIED，
    // 而外面看到的现象是 "Socket error: 连接被对方重置"，完全看不出是认证问题。
    if (!self->m_params.jumpPrivateKeyPath.isEmpty()) {
        ssh_key key = nullptr;
        const QByteArray path = self->m_params.jumpPrivateKeyPath.toUtf8();
        if (ssh_pki_import_privkey_file(path.constData(), nullptr, nullptr, nullptr, &key) == SSH_OK) {
            const int rc = ssh_userauth_publickey(session, nullptr, key);
            ssh_key_free(key);
            if (rc == SSH_AUTH_SUCCESS)
                return 0;
        }
    }
    // 没指定私钥（或者那把不管用）时再试 agent 和 ~/.ssh 下的默认 key。
    if (ssh_userauth_publickey_auto(session, nullptr, nullptr) == SSH_AUTH_SUCCESS)
        return 0;
    if (!self->m_params.jumpPassword.isEmpty()) {
        const QByteArray password = self->m_params.jumpPassword.toUtf8();
        if (ssh_userauth_password(session, nullptr, password.constData()) == SSH_AUTH_SUCCESS)
            return 0;
    }
    return -1;
}

int SshWorker::jumpVerifyKnownHost(ssh_session_struct *session, void *userdata)
{
    Q_UNUSED(userdata)
    // 跳板机的指纹这一轮只做"认识就过、不认识就拒"，**不弹确认框**。
    //
    // 弹框需要在工作线程和 GUI 之间再走一轮握手，而这个回调是在 libssh 建立
    // 跳板连接的内部流程里被调用的，跟主 session 的指纹确认是两个不同的时机，
    // 混在一起容易出"两个框叠着弹"这种状态。先做保守的一半：跳板机必须事先
    // 在 known_hosts 里（用系统 ssh 连一次就有了），否则明确拒绝而不是默默
    // 放行——放行等于对跳板机完全不做身份校验。
    return ssh_session_is_known_server(session) == SSH_KNOWN_HOSTS_OK ? 0 : -1;
}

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
    ssh_key_free(key);

    // 交给 GUI 线程决定。**不能自作主张接受**——指纹变化可能是中间人。
    m_hostKeyAnswered = false;
    emit hostKeyConfirmationNeeded(status, fingerprint);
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
    // 顺序跟 OpenSSH 客户端一致：先公钥（agent 和 ~/.ssh 里的默认 key、以及
    // 上面 ADD_IDENTITY 加进去的那个），再密码。公钥能过就不会去问密码。
    int rc = ssh_userauth_publickey_auto(m_session, nullptr, nullptr);
    if (rc == SSH_AUTH_SUCCESS)
        return true;

    if (!m_params.password.isEmpty()) {
        const QByteArray password = m_params.password.toUtf8();
        rc = ssh_userauth_password(m_session, nullptr, password.constData());
        if (rc == SSH_AUTH_SUCCESS)
            return true;
    }

    // 键盘交互（很多 2FA 走这条）。这一轮只应答"不需要用户输入"的那种——
    // 真正需要用户当场输入验证码的交互式提示要有 UI 配合，属于后续工作，
    // 这里如实报错而不是假装成功。
    rc = ssh_userauth_kbdint(m_session, nullptr, nullptr);
    while (rc == SSH_AUTH_INFO) {
        if (ssh_userauth_kbdint_getnprompts(m_session) > 0)
            break; // 有提示要人答，这一轮不支持
        rc = ssh_userauth_kbdint(m_session, nullptr, nullptr);
    }
    if (rc == SSH_AUTH_SUCCESS)
        return true;

    *error = tr("认证失败：%1").arg(sshError(m_session));
    return false;
}

bool SshWorker::openShell(QString *error)
{
    m_channel = ssh_channel_new(m_session);
    if (m_channel == nullptr || ssh_channel_open_session(m_channel) != SSH_OK) {
        *error = tr("打开会话通道失败：%1").arg(sshError(m_session));
        return false;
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

void SshWorker::pumpLoop()
{
    QByteArray buffer(kReadBufferSize, Qt::Uninitialized);
    while (!m_stopRequested.load()) {
        if (ssh_channel_is_eof(m_channel) || !ssh_channel_is_open(m_channel))
            break;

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
    if (m_cancelTransfers.exchange(false)) {
        // 三种时机都要覆盖，少一种就是"点了取消没反应"：
        //   a) 有一笔正在传 —— 中断它；
        //   b) 没有在传，但队列里还压着传输任务（取消恰好落在"排进队列"和
        //      "开始传"之间）—— 清掉它们，否则它们随后照样会跑完；
        //   c) 这一批已经跑完了 —— 什么都不用做，也不该发信号。
        // (b) 这一条最早漏掉了：清队列的动作藏在 abortTransferBatch() 里，而
        // 那时候 m_transferActive 和 m_transferBatch 都是 false，两个分支都
        // 不成立，取消被静默吞掉，文件照传不误。
        const bool hadQueued = purgeTransferTasks();
        if (m_transferActive)
            finishTransfer(false, tr("已取消")); // 内部会 abortTransferBatch()
        else if (m_transferBatch || hadQueued)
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
        m_transferBatch = true;
        if (!startTransfer(task)) {
            // 具体原因 startTransfer() 已经用 sftpFailed 报过了。这里要做的是
            // **终结整批**：不这么做的话队列一空就会走到下面那条"跑完了"的
            // 路径，发出 sftpTransferFinished(true)，界面上看起来是成功。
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
        tasks.append({(e.isDir && !e.isLink) ? SftpTask::Type::DownloadTree : SftpTask::Type::Download,
                      joinRemote(remoteDir, e.name), QDir(localDir).filePath(e.name)});
    }
    enqueueFront(tasks);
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
        tasks.append({info.isDir() ? SftpTask::Type::UploadTree : SftpTask::Type::Upload, info.absoluteFilePath(),
                      joinRemote(remoteDir, info.fileName())});
    }
    enqueueFront(tasks);
}

bool SshWorker::startTransfer(const SftpTask &task)
{
    const bool upload = task.type == SftpTask::Type::Upload;
    const QString localPath = upload ? task.path : task.other;
    const QString remotePath = upload ? task.other : task.path;

    m_transfer = ActiveTransfer{};
    m_transfer.upload = upload;
    m_transfer.remotePath = remotePath;
    m_transfer.localPath = localPath;
    m_transfer.name = remotePath.section(QLatin1Char('/'), -1);
    m_transfer.local = new QFile(localPath);

    const QByteArray rp = remotePath.toUtf8();
    if (upload) {
        if (!m_transfer.local->open(QIODevice::ReadOnly)) {
            emit sftpFailed(QStringLiteral("upload"),
                             tr("打不开本地文件 %1：%2").arg(localPath, m_transfer.local->errorString()));
            delete m_transfer.local;
            m_transfer.local = nullptr;
            return false;
        }
        m_transfer.total = static_cast<quint64>(m_transfer.local->size());
        // 截断已有内容：断点续传没做，不截断的话覆盖一个更小的文件会留下
        // 旧文件的尾巴，比重传一次糟糕得多。
        m_transfer.remote = sftp_open(m_sftp, rp.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (m_transfer.remote == nullptr) {
            emit sftpFailed(QStringLiteral("upload"),
                             tr("打不开远端文件 %1：%2").arg(remotePath, sshError(m_session)));
            delete m_transfer.local;
            m_transfer.local = nullptr;
            return false;
        }
    } else {
        m_transfer.remote = sftp_open(m_sftp, rp.constData(), O_RDONLY, 0);
        if (m_transfer.remote == nullptr) {
            emit sftpFailed(QStringLiteral("download"),
                             tr("打不开远端文件 %1：%2").arg(remotePath, sshError(m_session)));
            delete m_transfer.local;
            m_transfer.local = nullptr;
            return false;
        }
        if (sftp_attributes attrs = sftp_stat(m_sftp, rp.constData())) {
            m_transfer.total = attrs->size;
            sftp_attributes_free(attrs);
        }
        QDir().mkpath(QFileInfo(localPath).absolutePath());
        if (!m_transfer.local->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            emit sftpFailed(QStringLiteral("download"),
                             tr("写不了本地文件 %1：%2").arg(localPath, m_transfer.local->errorString()));
            sftp_close(m_transfer.remote);
            m_transfer.remote = nullptr;
            delete m_transfer.local;
            m_transfer.local = nullptr;
            return false;
        }
    }

    m_transfer.clock.start();
    m_transferActive = true;
    emit sftpTransferProgress(upload, m_transfer.name, 0, m_transfer.total, 0.0, queueSize());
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
                                      queueSize());
        }
    }
    return true;
}

bool SshWorker::purgeTransferTasks()
{
    QMutexLocker lock(&m_sftpMutex);
    // 只清传输任务：用户点的"取消传输"不该把刚点的刷新也一起吞掉。
    return m_sftpTasks.removeIf([](const SftpTask &t) {
               return t.type == SftpTask::Type::Upload || t.type == SftpTask::Type::UploadTree
                      || t.type == SftpTask::Type::Download || t.type == SftpTask::Type::DownloadTree;
           }) > 0;
}

void SshWorker::abortTransferBatch(const QString &message)
{
    purgeTransferTasks();
    m_transferBatch = false;
    emit sftpTransferFinished(false, message);
}

void SshWorker::finishTransfer(bool ok, const QString &message)
{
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
    if (!ok) {
        // 失败/取消：整批停掉，剩下的任务清空。继续传下一个文件只会让用户
        // 面对一串同样的失败。
        abortTransferBatch(message);
        return;
    }
    emit sftpTransferProgress(m_transfer.upload, m_transfer.name, m_transfer.done, m_transfer.total, 0.0,
                              queueSize());
    emit sftpOperationDone(m_transfer.upload ? QStringLiteral("upload") : QStringLiteral("download"),
                           m_transfer.upload ? parentDir(m_transfer.remotePath) : QString());
}

void SshWorker::closeSession()
{
    // 线程停止时可能正好有一笔传输在半路上——句柄要收掉。sftp_close() 必须
    // 在 sftp_free() 之前，而且都只能在这个线程上做。
    if (m_transferActive)
        finishTransfer(false, tr("已中断"));
    if (m_sftp != nullptr) {
        sftp_free(m_sftp);
        m_sftp = nullptr;
    }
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
