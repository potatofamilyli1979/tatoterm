#include "ssh/sshworker.h"

#include <QDebug>
#include <QThread>

#include <libssh/libssh.h>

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

SshWorker::SshWorker(ConnectParams params, QObject *parent) : QThread(parent), m_params(std::move(params)) {}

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
    }

    if (ssh_connect(m_session) != SSH_OK) {
        *error = QStringLiteral("连接失败：%1").arg(sshError(m_session));
        return false;
    }
    return true;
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

void SshWorker::closeSession()
{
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
