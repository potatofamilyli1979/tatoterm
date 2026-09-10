#include "ssh/sshworker.h"

#include <QDateTime>
#include <QDebug>
#include <QThread>

#include <libssh/callbacks.h>
#include <libssh/libssh.h>
#include <libssh/sftp.h>

namespace {
// poll 等待数据的超时。不能太大——工作线程要靠这个循环回来
// 检查停止请求、待发数据和待应用的尺寸。
constexpr int kReadTimeoutMs = 100;
constexpr int kReadBufferSize = 16 * 1024;

QString sshError(ssh_session session)
{
    const char *msg = session ? ssh_get_error(session) : nullptr;
    return msg && *msg ? QString::fromUtf8(msg) : QStringLiteral("未知错误");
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
    m_pendingListPaths.append(path);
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
        *error = QStringLiteral("无法创建 SSH 会话");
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
    if (!m_params.jumpHost.isEmpty()) {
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
        *error = QStringLiteral("连接失败：%1").arg(sshError(m_session));
        return false;
    }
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
        *error = QStringLiteral("主机指纹校验出错：%1").arg(sshError(m_session));
        return false;
    }

    // 取指纹给用户看。SHA256 是现在的惯例，跟 OpenSSH 显示的格式一致。
    ssh_key key = nullptr;
    if (ssh_get_server_publickey(m_session, &key) != SSH_OK) {
        *error = QStringLiteral("无法读取服务器公钥：%1").arg(sshError(m_session));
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
        *error = QStringLiteral("用户拒绝了服务器指纹");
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

    *error = QStringLiteral("认证失败：%1").arg(sshError(m_session));
    return false;
}

bool SshWorker::openShell(QString *error)
{
    m_channel = ssh_channel_new(m_session);
    if (m_channel == nullptr || ssh_channel_open_session(m_channel) != SSH_OK) {
        *error = QStringLiteral("打开会话通道失败：%1").arg(sshError(m_session));
        return false;
    }
    if (ssh_channel_request_pty_size(m_channel, "xterm-256color", m_params.cols, m_params.rows) != SSH_OK) {
        *error = QStringLiteral("申请 pty 失败：%1").arg(sshError(m_session));
        return false;
    }
    if (ssh_channel_request_shell(m_channel) != SSH_OK) {
        *error = QStringLiteral("启动 shell 失败：%1").arg(sshError(m_session));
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
        for (int isStderr = 0; isStderr <= 1; ++isStderr) {
            const int available =
                ssh_channel_poll_timeout(m_channel, isStderr == 0 ? kReadTimeoutMs : 0, isStderr);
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
        emit sftpFailed(QStringLiteral("open"), QStringLiteral("无法创建 SFTP 通道：%1").arg(sshError(m_session)));
        return false;
    }
    if (sftp_init(m_sftp) != SSH_OK) {
        emit sftpFailed(QStringLiteral("open"),
                         QStringLiteral("SFTP 初始化失败：%1").arg(sshError(m_session)));
        sftp_free(m_sftp);
        m_sftp = nullptr;
        return false;
    }
    emit sftpReady(sftp_server_version(m_sftp));
    return true;
}

void SshWorker::drainSftpRequests()
{
    QStringList paths;
    {
        QMutexLocker lock(&m_sftpMutex);
        paths.swap(m_pendingListPaths);
    }
    if (paths.isEmpty())
        return;
    if (!ensureSftp())
        return;

    for (const QString &path : paths) {
        const QByteArray p = path.toUtf8();
        // 先问服务端这个路径的绝对形式。"." / 相对路径 / 带 .. 的路径 / 家目录
        // 是符号链接，这些都只有服务端说了算，客户端猜不出来。失败就退回原样，
        // 不因为规范化不成功就整个列目录失败。
        QString resolved = path;
        if (char *canonical = sftp_canonicalize_path(m_sftp, p.constData())) {
            resolved = QString::fromUtf8(canonical);
            ssh_string_free_char(canonical);
        }
        sftp_dir dir = sftp_opendir(m_sftp, p.constData());
        if (dir == nullptr) {
            emit sftpFailed(QStringLiteral("list"),
                             QStringLiteral("打不开目录 %1：%2").arg(path, sshError(m_session)));
            continue;
        }
        QVector<SftpEntry> entries;
        while (sftp_attributes attrs = sftp_readdir(m_sftp, dir)) {
            // "." 和 ".." 不进列表——面包屑和树自己表达层级，列表里再放这两项
            // 只会让用户误点。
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
                // sftp_attributes 里有现成的 longname（ls -l 那种整行），但它
                // 的格式由服务端决定、不保证稳定；权限位自己按 POSIX 位拼，
                // 跨服务端一致。
                static const char *kBits = "rwxrwxrwx";
                QString perm;
                for (int i = 0; i < 9; ++i)
                    perm += (attrs->permissions & (1 << (8 - i))) ? QLatin1Char(kBits[i]) : QLatin1Char('-');
                e.permissions = perm;
            }
            entries.append(e);
            sftp_attributes_free(attrs);
        }
        sftp_closedir(dir);
        emit sftpListed(path, resolved, entries);
    }
}

void SshWorker::closeSession()
{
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
