#pragma once

#include <QMetaType>
#include <QString>

// 远程桌面（RDP / VNC / SPICE）连上之后能拿到的「远端标识」。
//
// 这三种协议都没有执行命令的通道（见 docs 里"系统探测"的讨论），所以拿不到
// 发行版/CPU/内存这些 HostFacts 级别的信息。但握手和首帧里确实有几个真实
// 信号，如实展示出来比留一整片空白有用：
//
//   RDP   服务端证书的 CN（FreeRDP 在证书校验回调里给的 commonName，通常
//         是主机名或域成员名）
//   VNC   RFB ServerInit 的 desktop name（服务端自报的字符串，常见
//         "Ubuntu 22.04" / "macOS" / 主机名；完全由服务端决定，不可信，
//         但作为一个"线索"很有用）
//   SPICE 分辨率 + guest agent 是否在线（agent 在，说明 guest 里装了
//         spice-vdagent，能做剪贴板/动态分辨率）
//
// 这些字段全都**只用于展示**，不参与任何自动化决策——不要拿 desktop name
// 去猜系统然后做部署之类的事情，那个方向已经明确否决过。
struct RemoteIdentity
{
    QString protocol;         // "RDP" / "VNC" / "SPICE"
    QString desktopName;      // VNC：ServerInit 的 desktop name
    QString certCommonName;   // RDP：服务端证书 CN
    int width = 0;            // 远端画面逻辑分辨率（首帧/握手后才有）
    int height = 0;
    bool agentConnected = false; // SPICE
    bool agentKnown = false;     // SPICE：连上之后才有意义
    qint64 observedAt = 0;       // epoch 秒

    bool isValid() const { return !protocol.isEmpty(); }

    QString resolutionText() const
    {
        return (width > 0 && height > 0) ? QStringLiteral("%1×%2").arg(width).arg(height) : QString();
    }
};

Q_DECLARE_METATYPE(RemoteIdentity)
