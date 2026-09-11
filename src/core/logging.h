#pragma once

#include <QString>

// 把 Qt 的日志（qDebug/qInfo/qWarning/qCritical）同时写进一个文件，方便事后
// 排查——在这之前"设置 · 关于"里那个日志目录永远是空的，因为根本没有任何
// 代码往文件写过东西。
//
// 几个刻意的选择：
//   - **同时保留 stderr 输出**。开发时从终端看日志比去翻文件方便，装上这个
//     处理器之后不该把原来的行为拿掉。
//   - **只接 Qt 自己的日志**。FreeRDP/libssh 那些库走自己的日志通道（WLog
//     等），不经过 qInstallMessageHandler，这里收不到——那是好事：协议层的
//     TRACE 日志量极大，而且会带上主机名、用户名这类信息。
//   - **不记密码**。这一层没法过滤调用方传进来的内容，所以约定在源头：
//     任何地方都不要把凭据 qDebug 出来。
namespace logging
{
// 日志文件所在目录（AppDataLocation/log）。"关于"页那一行显示的就是它。
QString logDirectory();
QString logFilePath();

// 在 main() 里尽早调用一次。重复调用是安全的（只装一次）。
void install();
} // namespace logging
