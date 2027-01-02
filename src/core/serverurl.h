#pragma once

#include <QSettings>
#include <QString>

// 服务器地址的唯一真源。原来只写在 syncclient.cpp 的匿名命名空间里；检查更新
// （update/updateservice.cpp）也要用同一个地址，又不该为此依赖整个 SyncClient
// （它拖着钥匙串、数据库那一大串）——抽到这里，两边读的是同一份。
namespace serverconfig
{
inline constexpr const char *kServerUrlKey = "sync/serverUrl";
// 线上服务器：tatoterm.afinetech.cn，HTTPS 当前临时用 9093（80/443 在国内大陆
// 需要 ICP 备案/接入，暂未启用）。旧的 http://49.232.32.237:8086 只保留给已发布
// 客户端走 API/WS，新客户端走这里。
// 本地起 dev 服务器(tools/assist-tests/README.md 里的 127.0.0.1:8811)时用设置页
// 把地址改过去，那一份存在 QSettings 的 sync/serverUrl 里，不会改到这里的默认值。
inline constexpr const char *kDefaultServerBaseUrl = "https://tatoterm.afinetech.cn:9093";

inline QString baseUrl()
{
    const QString configured = QSettings().value(QString::fromLatin1(kServerUrlKey)).toString().trimmed();
    return configured.isEmpty() ? QString::fromLatin1(kDefaultServerBaseUrl) : configured;
}
} // namespace serverconfig
