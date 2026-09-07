#pragma once

#include <QWidget>

// 设置 · 远程桌面——设计稿 8a/04。16 个控件里逐一核实过，只有 3 个在现有
// RDP/SPICE/VNC 会话实现里真的有可以挂靠的开关，已经接上真实读写(全局
// 默认，不是每条连接单独配——那需要 ConnectionProfile::protocolOptions
// 真的被读取，这一轮没做)：RDP 色深(rdpworker.cpp 里本来就有
// FreeRDP_ColorDepth 这个设置项，只是硬编码成了 32)、SPICE 剪贴板整体开关
// (spice-client-glib 的 clipboard grab/request 回调组)、SPICE 动态分辨率
// (agent)开关(SpiceView::resizeEvent()/SpiceSession 里 agent 就绪补发那处，
// 本来就在工作，只是没有开关)。其余 13 个(网络质量、RDP 音频/驱动器重定向/
// 字体平滑/桌面合成、SPICE 视频编码/USB 自动重定向/音频通道、VNC 压缩/
// 仅查看模式、默认缩放、RDP/VNC 剪贴板、切走 tab 暂停渲染、键鼠抓取模式)
// 在当前的协议客户端封装里完全没有对应能力(不是"没接默认值"，是这个功能
// 本身在 rdpworker.cpp/spiceclient.cpp/vncclient.cpp 里都不存在)，继续保持
// UI 占位(`setEnabled(false)`)，接上属于单独的 RDP/远程桌面协议层工作。
class SettingsRemoteDesktopPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsRemoteDesktopPage(QWidget *parent = nullptr);
};
