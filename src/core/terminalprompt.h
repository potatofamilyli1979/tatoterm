#pragma once

#include <QString>

// 终端“正在等待用户输入”的启发式识别。
//
// SSH 是纯字节流，本地 pty 也没有统一的“进程正在等输入”事件；apt、
// sudo、ssh-keygen 等交互提示只能从**最近输出**+一段时间的静默来推断。
// 这里只抓常见确认/密码/验证码/按键提示，宁可漏报也不要把普通 shell
// 提示符误报成等待输入。
namespace terminalprompt
{
enum class Kind
{
    None,
    Confirmation, // [Y/n]、Continue?、Are you sure?
    Choice,       // dpkg/apt 的 Y/I/N/O/D/Z、[默认选项=N]
    Password,     // password、passphrase、验证码
    Generic       // Press any key 等
};

QString stripAnsi(const QString &text);
Kind detect(const QString &recentOutput);
QString label(Kind kind);
} // namespace terminalprompt
