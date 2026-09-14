#pragma once

#include "remotedisplay/remotedisplayview.h"

#ifdef Q_OS_WIN
#include <QHash>
#endif

class VncClient;

// RemoteDisplayView 的 VNC(RFB)实现——画面/光标形状/坐标换算/滚轮累积/
// 显式抓取这些通用逻辑都在基类里，这里只处理 VNC 协议专属的部分：
// X11 keysym 键盘转发(不是 SPICE/RDP 那种 PC/AT 扫描码)、RFB 协议自己的
// 按钮位定义。VNC 没有"相对鼠标模式"这种概念，比 SpiceView 简单不少。
class VncView : public RemoteDisplayView
{
    Q_OBJECT

public:
    explicit VncView(VncClient *client, QWidget *parent = nullptr);

protected:
    void sendPointerPosition(int vmX, int vmY, int buttonMask) override;
    void sendButtonPress(PointerButton button, int buttonMask) override;
    void sendButtonRelease(PointerButton button, int buttonMask) override;
    void sendWheelClick(bool up, int buttonMask) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private:
    VncClient *m_client = nullptr;
#ifdef Q_OS_WIN
    // 按下时发出去的 keysym，按扫描码记住，松开时原样再发同一个。Windows 上
    // keysym 是从按键文本推出来的，松开那一刻修饰键状态可能已经变了(先松 Shift
    // 再松 A)，重新推会推出另一个 keysym，服务端就会以为原来那个键一直按着。
    QHash<quint32, quint32> m_pressedKeysyms;
#endif
};
