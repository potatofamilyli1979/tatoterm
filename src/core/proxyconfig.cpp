#include "core/proxyconfig.h"

namespace
{
// protocol_options["proxy"] 下面这几个键的名字。写成常量而不是散在代码里的
// 字面量——这块 JSON 会跟着账号同步跨设备走，键名一旦改动就是兼容性问题
// （老版本客户端读不出来会当成"没配代理"，属于可接受的降级，但至少别手滑
// 打错）。
constexpr char kProxyKey[] = "proxy";
constexpr char kTypeKey[] = "type";
constexpr char kHostKey[] = "host";
constexpr char kPortKey[] = "port";
constexpr char kUsernameKey[] = "username";
constexpr char kCredentialRefKey[] = "credential_ref";
} // namespace

QString proxyTypeCode(ProxyType type)
{
    switch (type) {
    case ProxyType::None:
        return QStringLiteral("none");
    case ProxyType::Http:
        return QStringLiteral("http");
    case ProxyType::Socks5:
        return QStringLiteral("socks5");
    }
    return QStringLiteral("none");
}

ProxyType proxyTypeFromCode(const QString &code)
{
    if (code == QStringLiteral("http"))
        return ProxyType::Http;
    if (code == QStringLiteral("socks5"))
        return ProxyType::Socks5;
    return ProxyType::None;
}

QString ProxyConfig::describe() const
{
    if (!isEnabled())
        return QString();
    // 类型名不翻译：SOCKS5/HTTP 是协议名，跟界面里的 SSH/RDP/SPICE/VNC 一样
    // 保持原样（见 connectiondialog.cpp 里 protocolLabel() 的处理）。
    const QString typeName = type == ProxyType::Http ? QStringLiteral("HTTP") : QStringLiteral("SOCKS5");
    if (host.isEmpty())
        return typeName;
    return QStringLiteral("%1 %2:%3").arg(typeName, host, QString::number(port));
}

ProxyConfig proxyConfigFromOptions(const QJsonObject &protocolOptions)
{
    ProxyConfig proxy;
    const QJsonObject o = protocolOptions.value(QLatin1String(kProxyKey)).toObject();
    if (o.isEmpty())
        return proxy;
    proxy.type = proxyTypeFromCode(o.value(QLatin1String(kTypeKey)).toString());
    proxy.host = o.value(QLatin1String(kHostKey)).toString();
    proxy.port = static_cast<quint16>(o.value(QLatin1String(kPortKey)).toInt());
    proxy.username = o.value(QLatin1String(kUsernameKey)).toString();
    proxy.credentialRef = o.value(QLatin1String(kCredentialRefKey)).toString();
    // 只信"类型非 none 且地址端口齐"的记录：同步过来的数据可能是别的版本
    // 写的，读不出有效配置就当没配，别拿着半个配置去连。
    if (!proxy.isValid())
        proxy.type = ProxyType::None;
    return proxy;
}

void setProxyConfigInOptions(QJsonObject *protocolOptions, const ProxyConfig &proxy)
{
    if (protocolOptions == nullptr)
        return;
    if (!proxy.isEnabled()) {
        protocolOptions->remove(QLatin1String(kProxyKey));
        return;
    }
    QJsonObject o;
    o[QLatin1String(kTypeKey)] = proxyTypeCode(proxy.type);
    o[QLatin1String(kHostKey)] = proxy.host;
    o[QLatin1String(kPortKey)] = static_cast<int>(proxy.port);
    o[QLatin1String(kUsernameKey)] = proxy.username;
    if (!proxy.credentialRef.isEmpty())
        o[QLatin1String(kCredentialRefKey)] = proxy.credentialRef;
    (*protocolOptions)[QLatin1String(kProxyKey)] = o;
}
