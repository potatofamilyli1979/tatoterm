#pragma once

#include "remotedisplay/remotedisplayview.h"

class SpiceClient;
class QTimer;

// RemoteDisplayView 的 SPICE 实现——画面/光标形状/坐标换算/滚轮累积/显式
// 抓取这些通用逻辑都在基类里，这里只处理 SPICE 协议专属的部分：
// Set-1 扫描码键盘转发、SPICE_MOUSE_BUTTON_* 按键映射、以及"相对鼠标模式"
// (SPICE_MOUSE_MODE_SERVER，RDP/VNC 没有对应语义，不放在基类)。
class SpiceView : public RemoteDisplayView
{
    Q_OBJECT

public:
    explicit SpiceView(SpiceClient *client, QWidget *parent = nullptr);

public slots:
    // 相对鼠标模式下服务端推送的指针位置(虚拟机画面坐标系)；只有
    // SPICE_MOUSE_MODE_SERVER 下才会真的收到，绝对模式下这个方法不会被
    // 调用，画面上的指针位置完全由本地鼠标决定(见基类默认实现)。
    void setCursorPosition(int vmX, int vmY);
    // 服务端确认过的鼠标模式变化——只认这个信号来驱动实际的抓取/相对移动
    // 逻辑切换，不要在请求切换那一刻就自己假设已经生效。做了防抖，避免
    // 服务端(比如虚拟机里还挂着 usb-tablet)在没有新请求的情况下高频来回
    // 翻转时，本地跟着一起疯狂 grabMouse()/releaseMouse()。
    void setRelativeMouseMode(bool relative);

protected:
    void sendPointerPosition(int vmX, int vmY, int buttonMask) override;
    void sendButtonPress(PointerButton button, int buttonMask) override;
    void sendButtonRelease(PointerButton button, int buttonMask) override;
    void sendWheelClick(bool up, int buttonMask) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    // Ctrl+Alt+End(交互规格固定组合)——SPICE 主机上标准的 Ctrl+Alt+Del
    // 组合键序列。
    void sendCtrlAltDelete() override;

    QPoint cursorOverlayPosition() const override;
    bool cursorOverlayVisible() const override;
    bool isExclusiveGrabActive() const override { return m_relativeMode; }
    void paintOverlay(QPainter &painter) override;

    void mouseMoveEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyRelativeMouseMode(bool relative);

    SpiceClient *m_client = nullptr;

    // Shift+Tab 被 Qt 归一成 Key_Backtab 后，修饰键要我们自己补发（见 .cpp 里
    // keyPressEvent() 那段）——这个标记保证松开时补发的顺序对得上。
    bool m_backtabSynthesized = false;

    // 相对鼠标模式相关状态——跟基类的 m_mouseGrabbed(按键拖拽期间的临时
    // 抓取)是两套独立的抓取，这里是"整段相对模式会话"级别的持续抓取。
    bool m_relativeMode = false;
    QPoint m_relativeCursorVmPos; // 服务端推送的指针位置(虚拟机画面坐标系)
    QPoint m_relativeLastPos;     // 上一次 mouseMoveEvent 的本地坐标，算 dx/dy 用

    QTimer *m_modeDebounceTimer = nullptr;
    bool m_pendingRelativeMode = false;
    static constexpr int kModeDebounceMs = 200;
};
