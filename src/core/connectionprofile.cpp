#include "core/connectionprofile.h"

QString connectionProtocolCode(ConnectionProtocol protocol)
{
    switch (protocol) {
    case ConnectionProtocol::Local:
        return QStringLiteral("local");
    case ConnectionProtocol::Ssh:
        return QStringLiteral("ssh");
    case ConnectionProtocol::Rdp:
        return QStringLiteral("rdp");
    case ConnectionProtocol::Spice:
        return QStringLiteral("spice");
    case ConnectionProtocol::Vnc:
        return QStringLiteral("vnc");
    }
    return QString();
}

ConnectionProtocol connectionProtocolFromCode(const QString &code)
{
    if (code == QStringLiteral("ssh"))
        return ConnectionProtocol::Ssh;
    if (code == QStringLiteral("rdp"))
        return ConnectionProtocol::Rdp;
    if (code == QStringLiteral("spice"))
        return ConnectionProtocol::Spice;
    if (code == QStringLiteral("vnc"))
        return ConnectionProtocol::Vnc;
    return ConnectionProtocol::Local;
}

QString sshAuthMethodCode(SshAuthMethod method)
{
    switch (method) {
    case SshAuthMethod::PrivateKey:
        return QStringLiteral("private_key");
    case SshAuthMethod::Password:
        return QStringLiteral("password");
    }
    return QString();
}

SshAuthMethod sshAuthMethodFromCode(const QString &code)
{
    if (code == QStringLiteral("password"))
        return SshAuthMethod::Password;
    return SshAuthMethod::PrivateKey;
}
