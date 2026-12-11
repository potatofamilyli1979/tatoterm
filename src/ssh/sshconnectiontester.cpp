#include "ssh/sshconnectiontester.h"

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QStringList>
#include <QTime>

#include <libssh/libssh.h>

#include "core/proxydialer.h"
#include "ssh/sshjumpauth.h"

namespace
{
// 单个阶段(建连/认证)最长等多久。取消时 ssh_connect() 要等它自己回来，所以
// 这个值也决定了点"取消"之后最坏等多久。
constexpr long kConnectTimeoutSecs = 10;
// 代理握手(连代理 + 代理协议)的超时，跟 proxydialer 的默认值一致。
constexpr int kProxyTimeoutMs = 15000;

QString sshError(ssh_session session)
{
    const char *msg = session ? ssh_get_error(session) : nullptr;
    return msg && *msg ? QString::fromUtf8(msg)
                       : QCoreApplication::translate("SshConnectionTester", "未知错误");
}

// SHA256 指纹，格式和 ssh-keygen -l 看到的一致。
QString serverFingerprint(ssh_session session)
{
    ssh_key key = nullptr;
    if (ssh_get_server_publickey(session, &key) != SSH_OK)
        return QString();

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
    return fingerprint;
}

// ssh_userauth_list() 返回的是 SSH_AUTH_METHOD_* 位掩码，不是字符串。
QString authMethodNames(int methods)
{
    QStringList names;
    if (methods & SSH_AUTH_METHOD_PUBLICKEY)
        names << QStringLiteral("publickey");
    if (methods & SSH_AUTH_METHOD_PASSWORD)
        names << QStringLiteral("password");
    if (methods & SSH_AUTH_METHOD_INTERACTIVE)
        names << QStringLiteral("keyboard-interactive");
    if (methods & SSH_AUTH_METHOD_HOSTBASED)
        names << QStringLiteral("hostbased");
    if (methods & SSH_AUTH_METHOD_GSSAPI_MIC)
        names << QStringLiteral("gssapi-with-mic");
    return names.join(QStringLiteral(", "));
}
} // namespace

SshConnectionTester::SshConnectionTester(TestParams params, QObject *parent)
    : QThread(parent), m_params(std::move(params))
{
    // 这两个枚举跨线程传到 GUI 线程，类型必须先注册，否则信号在运行时被
    // 静默丢弃（Qt 只在控制台打一行 warning），界面上表现为"点了没反应"。
    qRegisterMetaType<SshConnectionTester::LineLevel>("SshConnectionTester::LineLevel");
    qRegisterMetaType<SshConnectionTester::HostKeyStatus>("SshConnectionTester::HostKeyStatus");
    qRegisterMetaType<QVector<int>>("QVector<int>");
}

SshConnectionTester::~SshConnectionTester()
{
    requestStop();
    // run() 里最长的一处阻塞是 ssh_connect()(kConnectTimeoutSecs 秒)或代理
    // 握手(kProxyTimeoutMs)。调用方(测试弹窗)总是等线程结束再销毁这个对象，
    // 走到这里的等待只是为了兜底不留下一个还在跑的线程；真等不到就跟
    // SshWorker 一样强制收尾，而不是带着一个活线程析构。
    if (!isRunning())
        return;
    if (!wait(kConnectTimeoutSecs * 1000 + kProxyTimeoutMs + 1000)) {
        qWarning() << "[sshtester] 工作线程没有按时退出，强制终止";
        terminate();
        wait(500);
    }
}

void SshConnectionTester::requestStop()
{
    m_stopRequested = true;
    // 万一线程正卡在等待主机指纹确认上，也要能放行出去。
    m_hostKeyAnswered = true;
    m_hostKeyAccepted = false;
    m_kbdAnswered = true;
    m_kbdAccepted = false;
}

void SshConnectionTester::answerHostKey(bool accepted, bool remember)
{
    m_hostKeyAccepted = accepted;
    m_hostKeyRemember = remember;
    m_hostKeyAnswered = true;
}

void SshConnectionTester::answerKeyboardInteractive(bool accepted, const QStringList &answers)
{
    QMutexLocker lock(&m_kbdMutex);
    m_kbdAnswers = answers;
    m_kbdAccepted = accepted;
    m_kbdAnswered = true;
}

void SshConnectionTester::log(const QString &text, LineLevel level)
{
    emit logLine(QStringLiteral("%1  %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")), text),
                 level);
}

QString SshConnectionTester::targetLabel() const
{
    const quint16 port = m_params.port != 0 ? m_params.port : 22;
    if (m_params.username.isEmpty())
        return QStringLiteral("%1:%2").arg(m_params.host).arg(port);
    return QStringLiteral("%1@%2:%3").arg(m_params.username, m_params.host).arg(port);
}

void SshConnectionTester::run()
{
    QElapsedTimer total;
    total.start();

    log(tr("开始测试 %1").arg(targetLabel()));

    QString error;
    const bool ok = connectSession(&error) && verifyHostKey(&error) && authenticate(&error) &&
                    openSessionChannel(&error);
    closeSession();

    if (!ok) {
        if (m_stopRequested.load()) {
            const QString cancelled = tr("测试已取消");
            log(cancelled, LineLevel::Warning);
            emit testFinished(false, true, cancelled);
        } else {
            log(error, LineLevel::Error);
            emit testFinished(false, false, error);
        }
        return;
    }

    const QString summary = tr("连接成功 · 总耗时 %1 秒").arg(total.elapsed() / 1000.0, 0, 'f', 1);
    log(summary, LineLevel::Success);
    emit testFinished(true, false, summary);
}

bool SshConnectionTester::connectSession(QString *error)
{
    m_session = ssh_new();
    if (m_session == nullptr) {
        *error = tr("无法创建 SSH 会话");
        return false;
    }

    // 先吃 ~/.ssh/config——用户在那里配的 User/Port/IdentityFile/ProxyJump
    // 等等全部生效，我们不重新实现一份解析。**必须在设置我们自己的选项之前
    // 调**，理由见 sshworker.cpp 的 doConnect()。
    ssh_options_set(m_session, SSH_OPTIONS_HOST, m_params.host.toUtf8().constData());
    if (ssh_options_parse_config(m_session, nullptr) != SSH_OK)
        log(tr("读取 ~/.ssh/config 失败，忽略：%1").arg(sshError(m_session)), LineLevel::Warning);

    const QByteArray host = m_params.host.toUtf8();
    ssh_options_set(m_session, SSH_OPTIONS_HOST, host.constData());
    unsigned int port = m_params.port != 0 ? m_params.port : 22;
    ssh_options_set(m_session, SSH_OPTIONS_PORT, &port);
    if (!m_params.username.isEmpty()) {
        const QByteArray user = m_params.username.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_USER, user.constData());
    }
    if (!m_params.privateKeyPath.isEmpty()) {
        const QByteArray key = m_params.privateKeyPath.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_ADD_IDENTITY, key.constData());
    }
    long timeoutSecs = kConnectTimeoutSecs;
    ssh_options_set(m_session, SSH_OPTIONS_TIMEOUT, &timeoutSecs);

    if (m_params.proxy.isEnabled()) {
        log(tr("经代理 %1 连接 %2:%3 …").arg(m_params.proxy.describe(), m_params.host).arg(port));
        const ProxyDialResult dial =
            dialThroughProxy(m_params.proxy, m_params.proxyPassword, m_params.host, static_cast<quint16>(port),
                             kProxyTimeoutMs);
        if (!dial.ok()) {
            *error = tr("通过代理连接失败：%1").arg(dial.error);
            return false;
        }
        log(tr("代理握手完成"), LineLevel::Success);

        // 所有权从这一刻起归 libssh（ssh_free() 会关掉它），不能再自己 close。
        socket_t fd = static_cast<socket_t>(dial.fd);
        if (ssh_options_set(m_session, SSH_OPTIONS_FD, &fd) != SSH_OK) {
            *error = tr("无法把代理连接交给 libssh：%1").arg(sshError(m_session));
            return false;
        }
        // config 里的 ProxyCommand 跟我们给的 fd 互斥，挡掉，理由同 sshworker.cpp。
        ssh_options_set(m_session, SSH_OPTIONS_PROXYCOMMAND, "none");
    } else if (!m_params.jumpHost.isEmpty()) {
        log(tr("经跳板机 %1 连接 …").arg(m_params.jumpHost));
        const QByteArray jump = m_params.jumpHost.toUtf8();
        ssh_options_set(m_session, SSH_OPTIONS_PROXYJUMP, jump.constData());

        m_jumpCallbacks.userdata = this;
        m_jumpCallbacks.before_connection = nullptr;
        m_jumpCallbacks.verify_knownhost = &SshConnectionTester::jumpVerifyKnownHost;
        m_jumpCallbacks.authenticate = &SshConnectionTester::jumpAuthenticate;
        ssh_options_set(m_session, SSH_OPTIONS_PROXYJUMP_CB_LIST_APPEND, &m_jumpCallbacks);
    }

    QElapsedTimer step;
    step.start();
    if (ssh_connect(m_session) != SSH_OK) {
        *error = tr("无法连接到 %1:%2：%3").arg(m_params.host).arg(port).arg(sshError(m_session));
        return false;
    }

    const char *banner = ssh_get_serverbanner(m_session);
    const QString serverBanner = banner && *banner ? QString::fromUtf8(banner) : QString();
    log(tr("TCP 连接与 SSH 握手完成（%1 ms）%2")
            .arg(step.elapsed())
            .arg(serverBanner.isEmpty() ? QString() : QStringLiteral(" · ") + serverBanner),
        LineLevel::Success);
    return true;
}

bool SshConnectionTester::verifyHostKey(QString *error)
{
    if (m_stopRequested.load()) {
        *error = tr("测试已取消");
        return false;
    }

    const QString fingerprint = serverFingerprint(m_session);

    HostKeyStatus status = HostKeyStatus::Error;
    switch (ssh_session_is_known_server(m_session)) {
    case SSH_KNOWN_HOSTS_OK:
        log(tr("主机指纹已验证（known_hosts）%1")
                .arg(fingerprint.isEmpty() ? QString() : QStringLiteral(" · ") + fingerprint),
            LineLevel::Success);
        return true;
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

    log(tr("主机指纹需要确认：%1").arg(fingerprint), LineLevel::Warning);
    m_hostKeyAnswered = false;
    emit hostKeyConfirmationNeeded(status, fingerprint);
    while (!m_hostKeyAnswered.load()) {
        if (m_stopRequested.load()) {
            *error = tr("测试已取消");
            return false;
        }
        QThread::msleep(50);
    }
    if (!m_hostKeyAccepted.load()) {
        *error = tr("已取消：未确认主机指纹");
        return false;
    }

    if (m_hostKeyRemember.load()) {
        if (ssh_session_update_known_hosts(m_session) != SSH_OK)
            log(tr("写入 known_hosts 失败：%1").arg(sshError(m_session)), LineLevel::Warning);
        else
            log(tr("主机指纹已写入 known_hosts"), LineLevel::Success);
    }
    return true;
}

bool SshConnectionTester::authenticate(QString *error)
{
    if (m_stopRequested.load()) {
        *error = tr("测试已取消");
        return false;
    }

    // 先发一次 "none"，libssh 只有在这之后才会把服务器支持的认证方式填好。
    // 少数账号(比如只允许空密码)在这一步就成功了，那就没有必要再试别的。
    QElapsedTimer step;
    step.start();
    int rc = ssh_userauth_none(m_session, nullptr);
    if (rc == SSH_AUTH_SUCCESS) {
        log(tr("服务器允许免认证登录（none 方式通过）"), LineLevel::Success);
        return true;
    }

    const QString methods = authMethodNames(ssh_userauth_list(m_session, nullptr));
    if (!methods.isEmpty())
        log(tr("服务器允许的认证方式：%1").arg(methods));

    if (!m_params.privateKeyPath.isEmpty())
        log(tr("使用私钥：%1").arg(m_params.privateKeyPath));

    // 顺序跟 OpenSSH 客户端以及 SshWorker::authenticate() 一致：先公钥（agent
    // 和 ~/.ssh 里的默认 key、以及上面 ADD_IDENTITY 加进去的那个），再密码。
    step.restart();
    rc = ssh_userauth_publickey_auto(m_session, nullptr, nullptr);
    if (rc == SSH_AUTH_SUCCESS) {
        log(tr("公钥认证成功（%1 ms）").arg(step.elapsed()), LineLevel::Success);
        return true;
    }
    log(tr("公钥认证未通过：%1").arg(sshError(m_session)), LineLevel::Warning);

    if (m_params.password.isEmpty()) {
        log(tr("没有可用的密码，跳过密码认证"), LineLevel::Warning);
    } else {
        step.restart();
        const QByteArray password = m_params.password.toUtf8();
        rc = ssh_userauth_password(m_session, nullptr, password.constData());
        if (rc == SSH_AUTH_SUCCESS) {
            log(tr("密码认证成功（%1 ms）").arg(step.elapsed()), LineLevel::Success);
            return true;
        }
        log(tr("密码认证未通过：%1").arg(sshError(m_session)), LineLevel::Warning);
    }

    // 键盘交互（很多 TOTP/2FA 走这条）。和 SshWorker 一样把 prompts 交给
    // GUI；已经保存过密码时自动填密码，只让用户输入验证码。
    step.restart();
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
            if (!m_params.password.isEmpty() && text.contains(QStringLiteral("password"), Qt::CaseInsensitive)) {
                answers[i] = m_params.password;
            } else {
                askPrompts.append(text);
                askEchoFlags.append(echo != 0 ? 1 : 0);
                askIndexes.append(i);
            }
        }
        if (!askPrompts.isEmpty()) {
            log(tr("服务器要求键盘交互认证（可能是 TOTP/2FA）：%1").arg(askPrompts.join(QStringLiteral(" / "))),
                LineLevel::Warning);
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
    if (rc == SSH_AUTH_SUCCESS) {
        log(tr("键盘交互认证成功（%1 ms）").arg(step.elapsed()), LineLevel::Success);
        return true;
    }

    *error = tr("认证失败：%1（请检查用户名、私钥路径/权限，或者密码）").arg(sshError(m_session));
    return false;
}

bool SshConnectionTester::openSessionChannel(QString *error)
{
    if (m_stopRequested.load()) {
        *error = tr("测试已取消");
        return false;
    }

    QElapsedTimer step;
    step.start();
    ssh_channel channel = ssh_channel_new(m_session);
    if (channel == nullptr) {
        *error = tr("无法创建会话通道：%1").arg(sshError(m_session));
        return false;
    }
    if (ssh_channel_open_session(channel) != SSH_OK) {
        *error = tr("认证已通过，但服务器不允许打开会话通道：%1").arg(sshError(m_session));
        ssh_channel_free(channel);
        return false;
    }
    // 只开一个空通道确认服务器允许开会话（终端和 SFTP 都需要），然后立刻关掉
    // ——测试不在远端留下一个登录会话，也不执行"登录后执行"里的命令。
    ssh_channel_close(channel);
    ssh_channel_free(channel);

    log(tr("会话通道可用（%1 ms）").arg(step.elapsed()), LineLevel::Success);
    return true;
}

void SshConnectionTester::closeSession()
{
    if (m_session == nullptr)
        return;
    ssh_disconnect(m_session);
    ssh_free(m_session);
    m_session = nullptr;
}

int SshConnectionTester::jumpAuthenticate(ssh_session_struct *session, void *userdata)
{
    auto *self = static_cast<SshConnectionTester *>(userdata);
    const SshJumpCredentials credentials{self->m_params.jumpPrivateKeyPath, self->m_params.jumpPassword};
    return sshJumpAuthenticate(session, credentials);
}

int SshConnectionTester::jumpVerifyKnownHost(ssh_session_struct *session, void *userdata)
{
    Q_UNUSED(userdata)
    return sshJumpVerifyKnownHost(session);
}
