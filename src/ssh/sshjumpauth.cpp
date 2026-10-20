#include "ssh/sshjumpauth.h"

#include <libssh/libssh.h>

QString sshJumpTarget(const QString &username, const QString &host, quint16 port)
{
    QString dest;
    if (!username.isEmpty())
        dest += username + QStringLiteral("@");
    dest += host;
    if (port != 0 && port != 22)
        dest += QStringLiteral(":") + QString::number(port);
    return dest;
}

int sshJumpAuthenticate(ssh_session_struct *session, const SshJumpCredentials &credentials)
{
    // 跟主 session 同样的顺序：先公钥（包括下面显式加进去的那把），再密码。
    //
    // **不能只靠 ssh_options_set(SSH_OPTIONS_ADD_IDENTITY) + publickey_auto。**
    // 这个回调拿到的 session 已经连上了，identity 列表在那之前就定下来了，
    // 这时候再 ADD_IDENTITY 不生效——实测 publickey_auto 返回 SSH_AUTH_DENIED，
    // 而外面看到的现象是 "Socket error: 连接被对方重置"，完全看不出是认证问题。
    if (!credentials.privateKeyPath.isEmpty()) {
        ssh_key key = nullptr;
        const QByteArray path = credentials.privateKeyPath.toUtf8();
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
    if (!credentials.password.isEmpty()) {
        const QByteArray password = credentials.password.toUtf8();
        if (ssh_userauth_password(session, nullptr, password.constData()) == SSH_AUTH_SUCCESS)
            return 0;
    }
    return -1;
}

int sshJumpVerifyKnownHost(ssh_session_struct *session)
{
    return ssh_session_is_known_server(session) == SSH_KNOWN_HOSTS_OK ? 0 : -1;
}
