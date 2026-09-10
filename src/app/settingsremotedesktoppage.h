#pragma once

#include <QWidget>

// 设置 · 远程桌面——设计稿 8a/04。
//
// 16 个控件里现在有 11 个接了真实实现，5 个仍是占位（`setEnabled(false)`）。
//
// **接上的**：
//   通用   默认缩放、剪贴板（双向/仅本机→远端/关闭）、切走 tab 时暂停渲染、
//          键鼠抓取模式
//   RDP    色深
//   SPICE  视频编码首选、USB 重定向策略、剪贴板（走通用那一项）、动态分辨率
//   VNC    压缩档、仅查看模式、剪贴板（走通用那一项）
//
// **仍是占位的 5 个，全部是 RDP 的**：网络质量、音频重定向、驱动器重定向、
// 字体平滑、桌面合成。
//
// 这几个不是"FreeRDP 没有对应能力"——`FreeRDP_ConnectionType`、
// `FreeRDP_AllowFontSmoothing`、`FreeRDP_AllowDesktopComposition` 都是一行
// `freerdp_settings_set_*` 的事，音频/驱动器重定向要加载 rdpsnd/rdpdr 通道。
// 卡住的是**验证**：这台开发机上没有任何 RDP 服务端，写完了也没法确认它在
// 真实服务端上是什么行为。上一轮"跟随 cd"就是只在开发机上验过、结论完全
// 错误的例子，这次不重复。
//
// 要做的话先起一个真实服务端（`freerdp-shadow-x11` 能把当前 X 桌面共享成
// RDP），像 VNC/SPICE 那样在协议层面逐项验过再交。用户 2026-09-11 决定先
// 不做。
//
// RDP 的剪贴板（cliprdr 通道）同理，一并留在后面——通用那一项的副标题里
// 如实写了"RDP 还没有剪贴板通道"。
class SettingsRemoteDesktopPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsRemoteDesktopPage(QWidget *parent = nullptr);
};
