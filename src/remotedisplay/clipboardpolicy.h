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
// **RDP 目前不受这个设置影响**：cliprdr 通道还没接，RDP 会话根本没有剪贴板
// 功能。不是"设置不生效"，是这个功能在 rdpworker.cpp 里还不存在。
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
