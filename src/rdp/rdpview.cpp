#include "rdp/rdpview.h"
#include "rdp/rdpclient.h"

#include <QKeyEvent>
#include <QResizeEvent>

#include <freerdp/input.h>
#include <freerdp/scancode.h>

namespace
{
// 跟 spice/spiceview.cpp 里 extendedScancodeForEvdevKeycode() 完全一样的
// 表和推导逻辑——见那边的详细注释。之所以能直接照搬：Qt/X11 给出的
// nativeScanCode()-8 = evdev keycode = PC/AT Set-1 基础区扫描码这件事跟
// 目标协议是 SPICE 还是 RDP 无关(都是 Linux/X11 层面的事实)；而 RDP 的
// "扩展扫描码"编码规则(freerdp/scancode.h 的 MAKE_RDP_SCANCODE/KBDEXT，
// KBDEXT=0x0100)又恰好跟 SPICE inputs channel 的编码规则(去掉 0xE0 前缀、
// 剩下字节跟 0x100 或运算)数值上完全一致，两边不用做任何转换就能共用
// 同一张表。这里没有抽成共享头文件，是延续这份代码库已有的做法——VncView
// 的 X11 keysym 兜底表跟 SpiceView 的这张表也是分别独立维护，没有共享。
#ifndef Q_OS_WIN
constexpr quint32 kBaseScancodeMax = 0x58; // F12

quint32 extendedScancodeForEvdevKeycode(quint32 evdevKeycode)
{
    switch (evdevKeycode) {
    case 103: return 0x48 | 0x100; // KEY_UP
    case 108: return 0x50 | 0x100; // KEY_DOWN
    case 105: return 0x4B | 0x100; // KEY_LEFT
    case 106: return 0x4D | 0x100; // KEY_RIGHT
    case 102: return 0x47 | 0x100; // KEY_HOME
    case 107: return 0x4F | 0x100; // KEY_END
    case 104: return 0x49 | 0x100; // KEY_PAGEUP
    case 109: return 0x51 | 0x100; // KEY_PAGEDOWN
    case 110: return 0x52 | 0x100; // KEY_INSERT
    case 111: return 0x53 | 0x100; // KEY_DELETE
    case 96:  return 0x1C | 0x100; // KEY_KPENTER
    case 98:  return 0x35 | 0x100; // KEY_KPSLASH
    case 97:  return 0x1D | 0x100; // KEY_RIGHTCTRL
    case 100: return 0x38 | 0x100; // KEY_RIGHTALT
    case 125: return 0x5B | 0x100; // KEY_LEFTMETA
    case 126: return 0x5C | 0x100; // KEY_RIGHTMETA
    case 139: return 0x5D | 0x100; // KEY_COMPOSE(菜单键)
    default:  return 0;
    }
}
#endif // !Q_OS_WIN

// PC/AT Set-1 扫描码：Tab 与左 Shift。Shift+Tab 在 Qt 里被归一成 Key_Backtab
// （Shift 修饰位被清掉），而 RDP 这边修饰键是单独发的，所以这两个码要自己合成
// 一对按下/松开——见 keyPressEvent()。
constexpr quint32 kScancodeTab = 0x0F;
constexpr quint32 kScancodeShiftLeft = 0x2A;

// 把按键事件换算成 RDP 扫描码(PC/AT Set-1，扩展键带 KBDEXT=0x100)；换算不出
// 返回 0，调用方就不发。
quint32 rdpScancodeForEvent(const QKeyEvent *event)
{
#ifdef Q_OS_WIN
    // Windows 上 nativeScanCode() 取的是 WM_KEYDOWN lParam 的扫描码位段(Qt 用
    // 0x1FF 掩码)：低 8 位是 Set-1 扫描码，第 8 位是"扩展键"标志——跟 RDP 的
    // MAKE_RDP_SCANCODE(KBDEXT=0x100)编码逐位一致，不用换算。
    //
    // 上面那套"减 8 再查 evdev 表"是 X11 的规则(X11 keycode = 硬件扫描码 + 8)，
    // 原样搬到 Windows 上每个键都会错位：按 A(0x1E) 会发出 0x16，也就是 U。
    // 这种错编译完全看不出来，只有连上真实服务器敲键盘才暴露。
    return event->nativeScanCode() & 0x1FF;
#else
    const quint32 x11Keycode = event->nativeScanCode();
    const quint32 xtScancode = x11Keycode - 8;
    if (xtScancode >= 1 && xtScancode <= kBaseScancodeMax)
        return xtScancode;
    return extendedScancodeForEvdevKeycode(xtScancode);
#endif
}

// RDP 滚轮事件的旋转量：MS-RDPBCGR 的 TS_POINTER_EVENT 里 wheelRotationMask
// (低 9 位)约定一格实体滚轮 = 0x78(120)，跟 Win32 WHEEL_DELTA 是同一个值，
// 这份约定没有出现在本地 headers 的注释里(是协议规范里的内容)，每个 RDP
// 客户端实现(包括 xfreerdp)都是照这个值发的。
constexpr quint16 kWheelRotationUnits = 0x78;

quint16 buttonFlag(RemoteDisplayView::PointerButton button)
{
    switch (button) {
    case RemoteDisplayView::PointerButton::Left: return PTR_FLAGS_BUTTON1;
    case RemoteDisplayView::PointerButton::Middle: return PTR_FLAGS_BUTTON3;
    case RemoteDisplayView::PointerButton::Right: return PTR_FLAGS_BUTTON2;
    }
    return 0;
}
} // namespace

RdpView::RdpView(RdpClient *client, QWidget *parent) : RemoteDisplayView(parent), m_client(client) {}

void RdpView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    emit viewportResized(event->size());
}

void RdpView::sendPointerPosition(int vmX, int vmY, int buttonMask)
{
    Q_UNUSED(buttonMask); // RDP 的 MOVE 事件不带按钮状态，按钮状态由按下/松开各自的独立事件维护
    if (m_client)
        m_client->sendMouseEvent(PTR_FLAGS_MOVE, static_cast<quint16>(vmX), static_cast<quint16>(vmY));
}

void RdpView::sendButtonPress(PointerButton button, int buttonMask)
{
    Q_UNUSED(buttonMask);
    if (!m_client)
        return;
    const QPoint vmPos = widgetToVmCoords(localMousePos());
    m_client->sendMouseEvent(static_cast<quint16>(buttonFlag(button) | PTR_FLAGS_DOWN),
                              static_cast<quint16>(vmPos.x()), static_cast<quint16>(vmPos.y()));
}

void RdpView::sendButtonRelease(PointerButton button, int buttonMask)
{
    Q_UNUSED(buttonMask);
    if (!m_client)
        return;
    const QPoint vmPos = widgetToVmCoords(localMousePos());
    m_client->sendMouseEvent(buttonFlag(button), static_cast<quint16>(vmPos.x()), static_cast<quint16>(vmPos.y()));
}

void RdpView::sendWheelClick(bool up, int buttonMask)
{
    Q_UNUSED(buttonMask);
    if (!m_client)
        return;
    const QPoint vmPos = widgetToVmCoords(localMousePos());
    quint16 flags = PTR_FLAGS_WHEEL | kWheelRotationUnits;
    if (!up)
        flags |= PTR_FLAGS_WHEEL_NEGATIVE;
    m_client->sendMouseEvent(flags, static_cast<quint16>(vmPos.x()), static_cast<quint16>(vmPos.y()));
}

void RdpView::keyPressEvent(QKeyEvent *event)
{
    if (handleCaptureToggleKey(event) || handleCtrlAltDeleteKey(event))
        return; // Ctrl+Alt+Enter(切换抓取)/Ctrl+Alt+End(发送 Ctrl+Alt+Del)——见基类注释

    if (event->isAutoRepeat())
        return; // 不转发按键自动重复，只发首次按下/松开

    if (event->key() == Qt::Key_Backtab) {
        // Shift+Tab：Qt 把它归一成 Key_Backtab 并且把 ShiftModifier 清掉了，而
        // RDP 这边修饰键是**单独发**的（按 Shift 时会另发一个 Key_Shift
        // 事件），归一之后那个事件就没了——不补的话远端收到的是裸 Tab。
        if (m_client) {
            m_client->sendKeyEvent(kScancodeShiftLeft, true);
            m_client->sendKeyEvent(kScancodeTab, true);
            m_backtabSynthesized = true;
        }
        return;
    }

    if (!m_client)
        return;
    const quint32 scancode = rdpScancodeForEvent(event);
    if (scancode != 0)
        m_client->sendKeyEvent(scancode, true);
    // 不调用 QWidget::keyPressEvent，避免这个按键被本地当成 Tab/快捷键处理掉。
}

void RdpView::keyReleaseEvent(QKeyEvent *event)
{
    if (event->isAutoRepeat())
        return;

    if (event->key() == Qt::Key_Backtab && m_backtabSynthesized) {
        m_backtabSynthesized = false;
        if (m_client) {
            m_client->sendKeyEvent(kScancodeTab, false);
            m_client->sendKeyEvent(kScancodeShiftLeft, false);
        }
        return;
    }

    if (!m_client)
        return;
    const quint32 scancode = rdpScancodeForEvent(event);
    if (scancode != 0)
        m_client->sendKeyEvent(scancode, false);
}

void RdpView::sendCtrlAltDelete()
{
    if (!m_client)
        return;
    // 标准 Ctrl+Alt+Del 组合的 PC/AT Set-1 扫描码：左 Ctrl(0x1D)、左
    // Alt(0x38)、Delete(扩展扫描码 0x53|0x100，跟 extendedScancodeForEvdevKeycode()
    // 表里 KEY_DELETE 那一项是同一个值)——按下顺序 Ctrl→Alt→Del，松开
    // 顺序反过来，这是 Windows 登录界面能识别这个组合的标准做法。
    m_client->sendKeyEvent(0x1D, true);
    m_client->sendKeyEvent(0x38, true);
    m_client->sendKeyEvent(0x53 | 0x100, true);
    m_client->sendKeyEvent(0x53 | 0x100, false);
    m_client->sendKeyEvent(0x38, false);
    m_client->sendKeyEvent(0x1D, false);
}
