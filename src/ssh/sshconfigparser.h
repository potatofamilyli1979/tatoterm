#pragma once

#include <QString>
#include <QVector>

// ~/.ssh/config 里的一个 Host 条目（只取连接管理需要的字段）。
struct SshConfigHost
{
    QString alias;        // Host 行里的名字，作为连接名
    QString hostName;     // HostName，缺省等于 alias
    QString user;         // User，可空
    int port = 0;         // Port，0 = 未指定（导入时按 22 处理）
    QString identityFile; // 已展开 ~ 的私钥路径，可空
    QString proxyJump;    // 原样的 ProxyJump，可空；导入时尽量解析成跳板机连接
};

namespace sshconfigparser
{
// 当前用户默认的 ~/.ssh/config 路径（Windows 上是 C:/Users/<user>/.ssh/config）。
QString defaultConfigPath();

// 解析 config 文本。homeDir 用来展开 IdentityFile 里的 ~。
// 通配 Host（含 * / ? / !）不会生成条目，也不会把它的选项套到具体 Host 上。
QVector<SshConfigHost> parse(const QString &text, const QString &homeDir);
} // namespace sshconfigparser
