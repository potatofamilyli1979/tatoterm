#pragma once

#include <QJsonObject>
#include <QString>

// 每条连接可以单独配一个代理（SOCKS5 或 HTTP CONNECT）。目前只有 SSH 真正
// 接上了（见 ssh/sshworker.cpp 的 doConnect()），RDP/SPICE/VNC 按同一套结构
// 再逐个接——各协议库的能力差别很大，接入方式见 docs/ARCHITECTURE.md。
//
// 存放位置：**ConnectionProfile::protocolOptions 里的 "proxy" 键**，不新增
// 表列。两个理由：
//   1. protocol_options 本来就是"各协议专属参数"的口袋，而且在存/取/同步
//      链路上（ProfileStore 直接读写整块 JSON、SyncClient 的 payload 里也是
//      原样带过去，服务端是 JSONField），加代理不用动 SQLite 表结构、也不用
//      给服务端 serializer 加字段；
//   2. 代理**密码**不进这里——只存 credentialRef 指向系统密钥链，跟 profile
//      自己的密码是同一套做法（见 core/credentialstore.h）。
enum class ProxyType { None, Http, Socks5 };

QString proxyTypeCode(ProxyType type); // "none" / "http" / "socks5"
ProxyType proxyTypeFromCode(const QString &code);

struct ProxyConfig
{
    ProxyType type = ProxyType::None;
    QString host;
    quint16 port = 0;
    QString username;
    // 系统密钥链里代理密码的 key，空 = 没保存过密码（每次都让用户填，或者
    // 代理本身不要求认证）。跟 ConnectionProfile::credentialRef 是独立的两
    // 个条目——同一条连接的主机密码和代理密码不该互相覆盖。
    QString credentialRef;

    bool isEnabled() const { return type != ProxyType::None; }
    bool isValid() const { return !host.trimmed().isEmpty() && port != 0; }

    // 日志、状态栏、错误信息里用的一行描述。**不含密码**（见 core/logging.h
    // 里"凭据永不进日志"那条约定）。
    QString describe() const; // 例：SOCKS5 120.232.82.120:1081
};

ProxyConfig proxyConfigFromOptions(const QJsonObject &protocolOptions);
// type == None 时把 "proxy" 键整个删掉，而不是留一条 type=none 的空记录
// ——details 面板/同步 payload 里没必要出现"这条连接没配代理"的噪声。
void setProxyConfigInOptions(QJsonObject *protocolOptions, const ProxyConfig &proxy);
