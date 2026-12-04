#include "ssh/sshkeymanager.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <libssh/libssh.h>

namespace
{
QString errorText(int code)
{
    switch (code) {
    case SSH_AGAIN:
        return QStringLiteral("操作未完成");
    case SSH_ERROR:
        return QStringLiteral("SSH 库返回错误");
    default:
        return QStringLiteral("错误码 %1").arg(code);
    }
}

bool fillInfo(ssh_key key, const QString &privatePath, SshKeyInfo *info)
{
    char *base64 = nullptr;
    if (ssh_pki_export_pubkey_base64(key, &base64) != SSH_OK || base64 == nullptr)
        return false;
    info->privatePath = privatePath;
    info->publicPath = privatePath + QStringLiteral(".pub");
    info->type = QString::fromUtf8(ssh_key_type_to_char(ssh_key_type(key)));
    info->publicKey = QStringLiteral("%1 %2").arg(info->type, QString::fromUtf8(base64));
    const QByteArray raw = QByteArray::fromBase64(QByteArray(base64));
    const QByteArray digest = QCryptographicHash::hash(raw, QCryptographicHash::Sha256)
                                  .toBase64(QByteArray::Base64Encoding)
                                  .trimmed();
    info->fingerprint = QStringLiteral("SHA256:") + QString::fromLatin1(digest).remove(QLatin1Char('='));
    ssh_string_free_char(base64);
    return true;
}
} // namespace

QString sshkeymanager::defaultKeysDir()
{
    return QDir::homePath() + QStringLiteral("/.ssh");
}

bool sshkeymanager::generate(const QString &name, const QString &passphrase, SshKeyInfo *info, QString *error)
{
    if (name.trimmed().isEmpty() || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))) {
        if (error)
            *error = QStringLiteral("密钥名称不能为空，也不能包含路径分隔符。");
        return false;
    }
    const QString dir = defaultKeysDir();
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("无法创建目录 %1").arg(dir);
        return false;
    }
    const QString privatePath = dir + QLatin1Char('/') + name;
    if (QFileInfo::exists(privatePath)) {
        if (error)
            *error = QStringLiteral("%1 已存在").arg(privatePath);
        return false;
    }

    ssh_key key = nullptr;
    int rc = ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key);
    if (rc != SSH_OK || key == nullptr) {
        if (error)
            *error = errorText(rc);
        return false;
    }
    const QByteArray pass = passphrase.isEmpty() ? QByteArray() : passphrase.toUtf8();
    rc = ssh_pki_export_privkey_file(key, pass.isEmpty() ? nullptr : pass.constData(), nullptr, nullptr,
                                     privatePath.toUtf8().constData());
    if (rc != SSH_OK) {
        ssh_key_free(key);
        if (error)
            *error = errorText(rc);
        return false;
    }
    ssh_pki_export_pubkey_file(key, (privatePath + QStringLiteral(".pub")).toUtf8().constData());
    ssh_key_free(key);
    QFile::setPermissions(privatePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return inspect(privatePath, passphrase, info, error);
}

bool sshkeymanager::inspect(const QString &privatePath, const QString &passphrase, SshKeyInfo *info, QString *error)
{
    ssh_key key = nullptr;
    const QByteArray pass = passphrase.isEmpty() ? QByteArray() : passphrase.toUtf8();
    int rc = ssh_pki_import_privkey_file(privatePath.toUtf8().constData(),
                                         pass.isEmpty() ? nullptr : pass.constData(), nullptr, nullptr, &key);
    if (rc != SSH_OK || key == nullptr) {
        if (error)
            *error = errorText(rc);
        return false;
    }
    const bool ok = fillInfo(key, privatePath, info);
    ssh_key_free(key);
    if (!ok) {
        if (error)
            *error = QStringLiteral("读取公钥失败");
        return false;
    }
    const QString pubPath = privatePath + QStringLiteral(".pub");
    QFile pubFile(pubPath);
    if (pubFile.open(QIODevice::ReadOnly | QIODevice::Text))
        info->publicKey = QString::fromUtf8(pubFile.readAll()).trimmed();
    return true;
}

QString sshkeymanager::passphraseRef(const QString &privatePath)
{
    return QStringLiteral("ssh-key-passphrase:")
           + QString::fromLatin1(QCryptographicHash::hash(privatePath.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString sshkeymanager::readPublicKey(const QString &privatePath)
{
    QFile pubFile(privatePath + QStringLiteral(".pub"));
    if (pubFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString::fromUtf8(pubFile.readAll()).trimmed();
    SshKeyInfo info;
    if (inspect(privatePath, QString(), &info, nullptr))
        return info.publicKey;
    return QString();
}
