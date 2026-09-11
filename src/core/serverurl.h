#pragma once

#include <QSettings>
#include <QString>

// 服务器地址的唯一真源。原来只写在 syncclient.cpp 的匿名命名空间里；检查更新
// （update/updateservice.cpp）也要用同一个地址，又不该为此依赖整个 SyncClient
// （它拖着钥匙串、数据库那一大串）——抽到这里，两边读的是同一份。
namespace serverconfig
{
inline constexpr const char *kServerUrlKey = "sync/serverUrl";
inline constexpr const char *kDefaultServerBaseUrl = "http://127.0.0.1:8811";

inline QString baseUrl()
{
    const QString configured = QSettings().value(QString::fromLatin1(kServerUrlKey)).toString().trimmed();
    return configured.isEmpty() ? QString::fromLatin1(kDefaultServerBaseUrl) : configured;
}
} // namespace serverconfig
