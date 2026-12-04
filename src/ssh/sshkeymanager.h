#pragma once

#include <QString>

// 一把 SSH 密钥的展示信息。privatePath 是私钥文件；publicKey 是
// "ssh-ed25519 AAAA... comment" 整行（读 .pub，可能有用户注释）。
struct SshKeyInfo
{
    QString privatePath;
    QString publicPath;
    QString publicKey;
    QString type;
    QString fingerprint; // SHA256:...（OpenSSH 风格，去掉 base64 的 = 填充）
    bool encrypted = false;
};

namespace sshkeymanager
{
// ~/.ssh（Windows 上是 C:/Users/<user>/.ssh），生成和查找都在这。already
QString defaultKeysDir();
// 生成 Ed25519 密钥对到 <keysDir>/<name> 和 .pub；passphrase 可空。
bool generate(const QString &name, const QString &passphrase, SshKeyInfo *info, QString *error);
// 读私钥（passphrase 可空）并算出类型/公钥/指纹。加密密钥口令不对会失败。
bool inspect(const QString &privatePath, const QString &passphrase, SshKeyInfo *info, QString *error);
// 加密私钥的口令在系统密钥链里的 key（按私钥路径稳定生成）。
QString passphraseRef(const QString &privatePath);
// 直接读 .pub 的内容（没有 .pub 时用 inspect 的结果）。
QString readPublicKey(const QString &privatePath);
} // namespace sshkeymanager
