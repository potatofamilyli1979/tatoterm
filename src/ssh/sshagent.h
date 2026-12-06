#pragma once

#include <QString>
#include <QVector>

// 一把 ssh-agent 里的公钥。FIDO2/SK 密钥的私钥在硬件里，客户端只能通过
// agent 让它签名；这正是 libssh 的 ssh_userauth_publickey_auto() 走的路。
struct SshAgentKey
{
    QString type;      // ssh-ed25519 / sk-ssh-ed25519@openssh.com ...
    QString publicKey; // 整行，便于复制/展示
    QString comment;
    QString fingerprint; // SHA256:...，拿不到时为空
    bool hardware = false;
};

namespace sshagent
{
// 纯解析：ssh-add -L 的每一行 → SshAgentKey。hardware 按 sk- 前缀判断。
QVector<SshAgentKey> parseKeyList(const QString &output);
bool isHardwareKeyType(const QString &type);

// 当前 SSH_AUTH_SOCK 里的密钥。agent 没起来/没密钥时返回空，error 说明原因
// （"agent 里没有密钥" 不算错误，error 为空）。
QVector<SshAgentKey> listKeys(QString *error = nullptr);
} // namespace sshagent
