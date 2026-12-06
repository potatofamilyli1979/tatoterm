#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

// 一条可以存进连接配置的端口转发规则。跟 SshTunnelManager 里正在跑的那份
// 分开：这里是"配置"，那边是"运行态"。
//
// 存放位置是 ConnectionProfile::protocolOptions 的 "tunnels" 键，跟代理
// （core/proxyconfig.h）一样——不新增表结构、不碰同步 payload，服务端是
// JSONField，原样带过去。规则里不含任何凭据，不需要进密钥链。
enum class TunnelType { Local, Remote, Dynamic };

QString tunnelTypeCode(TunnelType type); // "local" / "remote" / "dynamic"
TunnelType tunnelTypeFromCode(const QString &code);

struct TunnelRule
{
    TunnelType type = TunnelType::Local;
    // local / dynamic：本地监听端口；remote：请求服务端监听的端口（0 = 让
    // 服务端挑，运行起来以后实际端口以远端返回的为准）。
    quint16 listenPort = 0;
    // 仅 remote：远端绑定地址，空 = 由服务端决定（通常 127.0.0.1 或 0.0.0.0，
    // 取决于 sshd 的 GatewayPorts）。
    QString bindAddress;
    // local / remote：目标主机。local 的那头在远端，remote 的那头在本机。
    QString targetHost;
    quint16 targetPort = 0;

    // 能拿去跑/能存下来的最低要求。remote 的 listenPort 允许 0。
    bool isValid() const;
    // 界面和错误信息里用的一行描述，例：
    //   "本地 127.0.0.1:3307 → 10.0.3.30:3306"
    //   "远程 127.0.0.1:9000 → 本机 127.0.0.1:3000"
    //   "SOCKS5 127.0.0.1:1080"
    QString describe() const;
};

// protocolOptions["tunnels"] 的读写。坏数据一律当空（配置坏了不该挡住连接），
// 不合法的单条规则直接跳过并在保存时丢掉。空列表会把这个键删掉，不留下
// "有配置但一条都没有"的噪声。
QVector<TunnelRule> tunnelRulesFromOptions(const QJsonObject &protocolOptions);
void setTunnelRulesInOptions(QJsonObject *protocolOptions, const QVector<TunnelRule> &rules);
