#include "core/tunnelrules.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonValue>

namespace
{
QString localEndpoint(quint16 port)
{
    return QStringLiteral("127.0.0.1:%1").arg(port);
}

QString remoteEndpoint(const QString &host, quint16 port)
{
    return QStringLiteral("%1:%2").arg(host).arg(port);
}
} // namespace

QString tunnelTypeCode(TunnelType type)
{
    switch (type) {
    case TunnelType::Local:
        return QStringLiteral("local");
    case TunnelType::Remote:
        return QStringLiteral("remote");
    case TunnelType::Dynamic:
        return QStringLiteral("dynamic");
    }
    return QStringLiteral("local");
}

TunnelType tunnelTypeFromCode(const QString &code)
{
    if (code == QLatin1String("remote"))
        return TunnelType::Remote;
    if (code == QLatin1String("dynamic"))
        return TunnelType::Dynamic;
    return TunnelType::Local;
}

bool TunnelRule::isValid() const
{
    switch (type) {
    case TunnelType::Local:
        return listenPort != 0 && !targetHost.trimmed().isEmpty() && targetPort != 0;
    case TunnelType::Dynamic:
        return listenPort != 0;
    case TunnelType::Remote:
        // 远端端口 0 = 让服务端挑，是合法的。
        return !targetHost.trimmed().isEmpty() && targetPort != 0;
    }
    return false;
}

QString TunnelRule::describe() const
{
    switch (type) {
    case TunnelType::Local:
        return QCoreApplication::translate("TunnelRule", "本地 %1 → %2")
            .arg(localEndpoint(listenPort), remoteEndpoint(targetHost, targetPort));
    case TunnelType::Dynamic:
        return QCoreApplication::translate("TunnelRule", "SOCKS5 %1").arg(localEndpoint(listenPort));
    case TunnelType::Remote:
        return QCoreApplication::translate("TunnelRule", "远程 %1 → 本机 %2")
            .arg(bindAddress.isEmpty() ? QString::number(listenPort)
                                       : remoteEndpoint(bindAddress, listenPort),
                 remoteEndpoint(targetHost, targetPort));
    }
    return QString();
}

QVector<TunnelRule> tunnelRulesFromOptions(const QJsonObject &protocolOptions)
{
    QVector<TunnelRule> rules;
    const QJsonValue value = protocolOptions.value(QStringLiteral("tunnels"));
    if (!value.isArray())
        return rules;

    for (const QJsonValue &entry : value.toArray()) {
        if (!entry.isObject())
            continue;
        const QJsonObject object = entry.toObject();
        TunnelRule rule;
        rule.type = tunnelTypeFromCode(object.value(QStringLiteral("type")).toString());
        rule.listenPort = static_cast<quint16>(object.value(QStringLiteral("listenPort")).toInt());
        rule.bindAddress = object.value(QStringLiteral("bindAddress")).toString().trimmed();
        rule.targetHost = object.value(QStringLiteral("targetHost")).toString().trimmed();
        rule.targetPort = static_cast<quint16>(object.value(QStringLiteral("targetPort")).toInt());
        // 单条坏数据跳过，不因为一条规则把整份配置废掉。
        if (rule.isValid())
            rules.append(rule);
    }
    return rules;
}

void setTunnelRulesInOptions(QJsonObject *protocolOptions, const QVector<TunnelRule> &rules)
{
    if (protocolOptions == nullptr)
        return;

    QJsonArray array;
    for (const TunnelRule &rule : rules) {
        if (!rule.isValid())
            continue;
        QJsonObject object;
        object.insert(QStringLiteral("type"), tunnelTypeCode(rule.type));
        object.insert(QStringLiteral("listenPort"), static_cast<int>(rule.listenPort));
        if (!rule.bindAddress.isEmpty())
            object.insert(QStringLiteral("bindAddress"), rule.bindAddress);
        if (!rule.targetHost.isEmpty())
            object.insert(QStringLiteral("targetHost"), rule.targetHost);
        if (rule.targetPort != 0)
            object.insert(QStringLiteral("targetPort"), static_cast<int>(rule.targetPort));
        array.append(object);
    }

    if (array.isEmpty())
        protocolOptions->remove(QStringLiteral("tunnels"));
    else
        protocolOptions->insert(QStringLiteral("tunnels"), array);
}
