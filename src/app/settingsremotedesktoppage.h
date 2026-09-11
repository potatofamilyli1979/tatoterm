#pragma once

#include <QWidget>

// 设置 · 远程桌面——设计稿 8a/04。
//
// **17 个控件全部接了真实实现**，没有占位了（新增了一个"图形管线"下拉）。
//
// **接上的**：
//   通用   默认缩放、剪贴板（双向/仅本机→远端/关闭）、切走 tab 时暂停渲染、
//          键鼠抓取模式
//   RDP    色深、网络质量、音频重定向、驱动器重定向、字体平滑、桌面合成、
//          图形管线（GFX）
//   SPICE  视频编码首选、USB 重定向策略、剪贴板（走通用那一项）、动态分辨率
//   VNC    压缩档、仅查看模式、剪贴板（走通用那一项）
//
// RDP 那几项 2026-09-11 补齐，用**真实的 Windows 10 虚拟机**逐项验过（回读
// FreeRDP 协商之后的 rdpSettings，不是回读我们写进 QSettings 的值）。三个
// 组合各 10-11 项断言全过，见 rdpworker.cpp 的 applyUserSettings()。
//
// RDP 的剪贴板（cliprdr 通道）同理，一并留在后面——通用那一项的副标题里
// 如实写了"RDP 还没有剪贴板通道"。
class SettingsRemoteDesktopPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsRemoteDesktopPage(QWidget *parent = nullptr);
};
