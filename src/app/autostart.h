#pragma once

#include <QString>

// 开机自启动(设置 · 通用 · 开机自动启动)。
//   Linux   写 XDG autostart 条目 ~/.config/autostart/tatoterm.desktop，见
//           docs/ARCHITECTURE.md 第 8 节。
//   Windows 写 HKCU\Software\Microsoft\Windows\CurrentVersion\Run 下的 "TatoTerm"
//           值(命令行 "exe 绝对路径" --tray)，见 docs/PORTING_WINDOWS.md。
// 下面几个函数名(filePath/writeFile/removeFile)沿用 Linux 版的叫法，Windows 上
// "文件"指的是那个注册表值。
//
// 单独拆成一个模块(而不是继续留在 settingsgeneralpage.cpp 的匿名命名空间里)
// 是因为同一份内容有两个使用者，两边必须完全一致：
//   · 设置页——开关的勾选状态按"文件是否存在"初始化，切换时写/删这个文件；
//   · main.cpp——启动时认一下"这次是不是被登录自启动拉起来的"，并顺手把
//     老版本写下的旧条目原地升级一遍(upgradeLegacyEntry())。
namespace autostart
{

// 写在条目 Exec= 行里的命令行开关。"被登录自启动拉起来"这个事实由它承载，
// 不去猜父进程/环境变量——XDG autostart 规范没有规定任何"我是被自启动拉
// 起来的"标记，靠桌面环境各自的痕迹去猜等于给自己绑一套平台分支。从应用
// 菜单/终端手动启动时没有这个参数，照旧直接显示主窗口。
inline constexpr const char *kTrayFlag = "--tray";

// ~/.config/autostart/tatoterm.desktop
QString filePath();
bool exists();

// macOS LaunchAgent plist 内容（纯函数，单测用）。Linux/Windows 构建也能调，
// 只是文件里不会用到。programPath 是 .app 里的可执行文件路径。
QString macLaunchAgentContents(const QString &programPath);

// 写/删条目，返回是否成功。内容照抄 assets/tatoterm.desktop(那是应用菜单
// 里的条目，Exec 不带任何参数)再加一行 X-GNOME-Autostart-enabled=true——
// 后者不是 XDG autostart 规范要求的字段，但 GNOME/大多数桌面环境认这个键
// 管"用户在设置里临时关掉了这个自启动项"，写上更保险(哪怕当前桌面环境不
// 认，也无害)。跟应用菜单条目的唯一区别是 Exec 带上 kTrayFlag。
bool writeFile();
bool removeFile();
bool setEnabled(bool enabled);

// 启动时调一次：条目存在、且 Exec= 行是"老版本写下的、不带 kTrayFlag"那种
// 时，只把这一行补上参数，其余行原样保留(用户可能自己加过
// X-GNOME-Autostart-Delay 之类的键，也可能把 Exec 改成了绝对路径)。
// 条目不存在 / 内容已经是对的 / 找不到 Exec= 行，都原样不动。
// 返回是否真的改了文件。
bool upgradeLegacyEntry();

} // namespace autostart
