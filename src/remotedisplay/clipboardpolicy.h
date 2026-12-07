#pragma once

#include <QSettings>
#include <QString>

// 远程桌面的剪贴板策略（设置页"远程桌面 · 通用 · 剪贴板"）。三个协议共用
// 同一个设置项，所以放在这里而不是各自的客户端里。
//
// 两个方向是**分开判断**的，不是一个总开关：
//   Bidirectional  双向
//   LocalToRemote  仅本机→远端。本机复制的东西能粘到远端，远端复制的东西
//                  不会污染本机剪贴板——运维里很常见的诉求（远端是别人的
//                  机器，不想让它随便改你的剪贴板）。
//   Disabled       两个方向都关
//
// RDP 也接这个设置：rdpworker.cpp 的 cliprdr 只处理 CF_UNICODETEXT 文本，
// 文件剪贴板(BMP/PNG/文件列表)还没做；两个方向仍按这里的策略分别判断。
namespace clipboardpolicy
{
enum class Mode { Bidirectional, LocalToRemote, Disabled };

inline Mode current()
{
    QSettings settings;
    const QString value = settings.value(QStringLiteral("remoteDesktop/clipboardMode")).toString();
    if (value == QStringLiteral("localToRemote"))
        return Mode::LocalToRemote;
    if (value == QStringLiteral("disabled"))
        return Mode::Disabled;
    if (value == QStringLiteral("bidirectional"))
        return Mode::Bidirectional;
    // 没设过这个键：沿用更早那个只有 SPICE 用的布尔开关
    // remoteDesktop/spiceClipboardEnabled，免得已经关掉过剪贴板的用户升级
    // 之后剪贴板又自己打开了。
    return settings.value(QStringLiteral("remoteDesktop/spiceClipboardEnabled"), true).toBool()
               ? Mode::Bidirectional
               : Mode::Disabled;
}

// 本机 -> 远端（本地复制的内容送到远端去）
inline bool allowLocalToRemote() { return current() != Mode::Disabled; }
// 远端 -> 本机（远端复制的内容写进本机剪贴板）
inline bool allowRemoteToLocal() { return current() == Mode::Bidirectional; }
} // namespace clipboardpolicy
