#include "vnc/vncview.h"
#include "vnc/vncclient.h"

#include <QKeyEvent>

#include <rfb/keysym.h>

namespace
{
// nativeVirtualKey() 取不到值时(非 X11 平台，或者极少数合成事件)的兜底
// 表——只覆盖常用的非打印键，可打印字符走下面 keysymForEvent() 里
// Latin-1 直接映射那条路径，不需要在这张表里逐个列。
quint32 qtKeyToKeysymFallback(int qtKey)
{
    switch (qtKey) {
    case Qt::Key_Backspace: return XK_BackSpace;
    case Qt::Key_Tab: return XK_Tab;
    // Shift+Tab：Qt 用的是 Key_Backtab(X11 下 nativeVirtualKey() 给 0 ✗)，
    // RFB 这边本来就是 X11 keysym，直接发 ISO_Left_Tab——这是 X11 里
    // "Shift 按着的 Tab"的标准 keysym，不需要自己合成 Shift。
    case Qt::Key_Backtab: return XK_ISO_Left_Tab;
    case Qt::Key_Return:
    case Qt::Key_Enter: return XK_Return;
    case Qt::Key_Escape: return XK_Escape;
    case Qt::Key_Delete: return XK_Delete;
    case Qt::Key_Home: return XK_Home;
    case Qt::Key_End: return XK_End;
    case Qt::Key_Left: return XK_Left;
    case Qt::Key_Up: return XK_Up;
    case Qt::Key_Right: return XK_Right;
    case Qt::Key_Down: return XK_Down;
    case Qt::Key_PageUp: return XK_Page_Up;
    case Qt::Key_PageDown: return XK_Page_Down;
    case Qt::Key_Insert: return XK_Insert;
    case Qt::Key_Shift: return XK_Shift_L;
    case Qt::Key_Control: return XK_Control_L;
    case Qt::Key_Alt: return XK_Alt_L;
    case Qt::Key_Meta: return XK_Super_L;
    // CapsLock 不转发：Linux/X11 的 nativeVirtualKey() 已经把本地 CapsLock
    // 的大小写算进 keysym（CapsLock 开着时 D 键就是 XK_D）；再发
    // XK_Caps_Lock 会把远端锁定状态也切一次，大小写被算两遍。统一由本地
    // 按键产生的 keysym 决定，跟 Windows 分支的策略一致。
    case Qt::Key_CapsLock: return 0;
    case Qt::Key_F1: return XK_F1;
    case Qt::Key_F2: return XK_F2;
    case Qt::Key_F3: return XK_F3;
    case Qt::Key_F4: return XK_F4;
    case Qt::Key_F5: return XK_F5;
    case Qt::Key_F6: return XK_F6;
    case Qt::Key_F7: return XK_F7;
    case Qt::Key_F8: return XK_F8;
    case Qt::Key_F9: return XK_F9;
    case Qt::Key_F10: return XK_F10;
    case Qt::Key_F11: return XK_F11;
    case Qt::Key_F12: return XK_F12;
    default: return 0;
    }
}

#ifndef Q_OS_WIN
quint32 keysymForEvent(QKeyEvent *event)
{
    // CapsLock 不转发。原因见下面 Windows 分支同一行的注释：nativeVirtualKey()
    // 在 X11/XCB 下已经按本地 CapsLock 状态给出了大写/小写 keysym，再把
    // XK_Caps_Lock 发给远端会让服务端把自己的锁定状态也切换一次，导致大小写
    // 被计算两遍，表现为 CapsLock 不生效。大小写只由本地状态决定，也跟本机
    // 键盘指示灯一致。
    if (event->key() == Qt::Key_CapsLock)
        return 0;

    // Shift+Tab 先短路掉：不能指望 nativeVirtualKey()，X11 下它对 Tab 类按键
    // 给的是 XK_Tab，Shift 的语义就丢了(远端收到裸 Tab，vim 里往前跳而不是
    // 缩进)。ISO_Left_Tab 才是 X11 里"Shift 按着的 Tab"那个标准 keysym，RFB
    // 直接照发即可，不需要自己合成一个 Shift。
    if (event->key() == Qt::Key_Backtab)
        return XK_ISO_Left_Tab;

    // X11/XCB 平台插件下，nativeVirtualKey() 返回的就是真正的 X11
    // keysym——VNC(RFB)协议要的正好是这个，不需要任何转换表。这是目前
    // 唯一支持的平台(Windows 移植单独立项，见 docs/ARCHITECTURE.md)，
    // 下面两条只是取不到 native 值时的兜底。
    const quint32 native = event->nativeVirtualKey();
    if (native != 0)
        return native;

    const quint32 mapped = qtKeyToKeysymFallback(event->key());
    if (mapped != 0)
        return mapped;

    // 最后的兜底——可打印字符：X11 keysym 在 0x20~0xFF 这一段跟
    // Latin-1/Unicode 码点直接相等，这是 X11 协议自己的规定，不是巧合。
    const QString text = event->text();
    if (!text.isEmpty()) {
        const ushort ch = text.at(0).unicode();
        if (ch >= 0x20 && ch <= 0xFF)
            return ch;
    }
    return 0;
}
#else
// Windows 版。**不能用 nativeVirtualKey()**：Windows 上它返回的是 VK_* 虚拟键码，
// 不是 X11 keysym。两者只有大写字母和数字碰巧数值相同，小写字母、回车
// (VK_RETURN=0x0D，而 XK_Return=0xFF0D)、退格、方向键全都会发错——而且因为
// 大写字母"看起来能用"，这种错很容易在粗测时被漏掉。
//
// 顺序：
//   1. 非打印键(回车/方向/F 键/修饰键……)查表；
//   2. 可打印字符用 text()——大小写、Shift 组合出来的符号、当前键盘布局都已经
//      由系统算好了，X11 keysym 在 0x20~0xFF 这段又跟 Latin-1 码点相等；
//   3. Ctrl+字母时 text() 是控制字符(Ctrl+C 是 0x03)，用不了，退回按键本身，
//      映射成**小写**字母的 keysym——X11 上 Ctrl+C 发的也是 XK_c，不是 XK_C。
quint32 keysymForEventWindows(QKeyEvent *event)
{
    // 共用表里没有、但 Windows 键盘上常用的几个。
    switch (event->key()) {
    // CapsLock **不转发**。下面第 2 步用的 text() 已经带上了本地 CapsLock 的
    // 效果(开着时 d 键发的就是 XK_D)，再把 XK_Caps_Lock 发过去切换远端的锁定
    // 状态，大小写就被算了两遍：服务端收到 XK_D 时自己的 Lock 也开着，为了
    // 打出 D 会补一个假 Shift，Shift+Lock 又抵消成小写，表现为 CapsLock 不生效
    // (日志实测：CapsLock 前后发出的 keysym 已经在 0x64/0x44 之间正确切换，
    // 远端却表现为 CapsLock 不生效)。大小写只由本地状态决定，也跟本机键盘指示灯一致。
    case Qt::Key_CapsLock: return 0;
    case Qt::Key_Menu: return XK_Menu;
    case Qt::Key_Pause: return XK_Pause;
    case Qt::Key_Print: return XK_Print;
    case Qt::Key_NumLock: return XK_Num_Lock;
    case Qt::Key_ScrollLock: return XK_Scroll_Lock;
    case Qt::Key_AltGr: return XK_ISO_Level3_Shift;
    default: break;
    }
    const quint32 special = qtKeyToKeysymFallback(event->key());
    if (special != 0)
        return special;

    const QString text = event->text();
    if (text.size() == 1) {
        const ushort ch = text.at(0).unicode();
        if (ch >= 0x20 && ch <= 0xFF)
            return ch;
    }

    const int key = event->key();
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return quint32('a' + (key - Qt::Key_A));
    // Qt::Key 在 ASCII 可打印段(数字、标点)的取值就是字符本身
    if (key >= 0x20 && key <= 0x7E)
        return quint32(key);
    return 0;
}
#endif
} // namespace

VncView::VncView(VncClient *client, QWidget *parent) : RemoteDisplayView(parent), m_client(client) {}

void VncView::sendPointerPosition(int vmX, int vmY, int buttonMask)
{
    if (m_client)
        m_client->sendPointerEvent(vmX, vmY, buttonMask);
}

void VncView::sendButtonPress(PointerButton button, int buttonMask)
{
    Q_UNUSED(button); // buttonMask 已经包含了这次按下的那一位，VNC 不需要单独区分是哪个键
    if (m_client) {
        const QPoint vmPos = widgetToVmCoords(localMousePos());
        m_client->sendPointerEvent(vmPos.x(), vmPos.y(), buttonMask);
    }
}

void VncView::sendButtonRelease(PointerButton button, int buttonMask)
{
    Q_UNUSED(button);
    if (m_client) {
        const QPoint vmPos = widgetToVmCoords(localMousePos());
        m_client->sendPointerEvent(vmPos.x(), vmPos.y(), buttonMask);
    }
}

void VncView::sendWheelClick(bool up, int buttonMask)
{
    if (!m_client)
        return;
    // RFB 协议把滚轮建模成两个额外的"虚拟按钮"位(bit3=向上、bit4=向下)，
    // 跟真实按键一样是"按一下就松开"，不是持续按住——buttonMask 参数是
    // 当前真实按住的那几个键(左中右)，滚轮位是叠加发一次之后立刻清掉，
    // 不能让它跟真实按键状态混在一起持续存在。
    constexpr int kWheelUpBit = 1 << 3;
    constexpr int kWheelDownBit = 1 << 4;
    const int wheelBit = up ? kWheelUpBit : kWheelDownBit;
    const QPoint vmPos = widgetToVmCoords(localMousePos());
    m_client->sendPointerEvent(vmPos.x(), vmPos.y(), buttonMask | wheelBit);
    m_client->sendPointerEvent(vmPos.x(), vmPos.y(), buttonMask);
}

void VncView::keyPressEvent(QKeyEvent *event)
{
    if (handleCaptureToggleKey(event))
        return; // Ctrl+Alt+Enter(切换抓取)——见基类注释。VNC 没有 Ctrl+Alt+Del
                 // 的对应语义，不接 handleCtrlAltDeleteKey()。

    if (event->isAutoRepeat())
        return; // 不转发按键自动重复，只发首次按下/松开
#ifdef Q_OS_WIN
    const quint32 keysym = keysymForEventWindows(event);
    if (keysym == 0)
        return;
    // 合成事件的扫描码可能是 0，那种就不记，松开时退回重新推算。
    if (event->nativeScanCode() != 0)
        m_pressedKeysyms.insert(event->nativeScanCode(), keysym);
    if (m_client)
        m_client->sendKeyEvent(keysym, true);
#else
    const quint32 keysym = keysymForEvent(event);
    if (keysym != 0 && m_client)
        m_client->sendKeyEvent(keysym, true);
#endif
}

void VncView::keyReleaseEvent(QKeyEvent *event)
{
    if (event->isAutoRepeat())
        return;
#ifdef Q_OS_WIN
    // 优先发按下时记下的那个，见头文件里 m_pressedKeysyms 的说明。
    quint32 keysym = m_pressedKeysyms.take(event->nativeScanCode());
    if (keysym == 0)
        keysym = keysymForEventWindows(event);
    if (keysym != 0 && m_client)
        m_client->sendKeyEvent(keysym, false);
#else
    const quint32 keysym = keysymForEvent(event);
    if (keysym != 0 && m_client)
        m_client->sendKeyEvent(keysym, false);
#endif
}
