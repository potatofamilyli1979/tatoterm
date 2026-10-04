#include "spice/spiceview.h"
#include "spice/spiceclient.h"

#include <QColor>
#include <QCursor>
#include <QKeyEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QSettings>
#include <QTimer>

#include <cstdlib>

#include <spice/enums.h>

SpiceView::SpiceView(SpiceClient *client, QWidget *parent) : RemoteDisplayView(parent), m_client(client)
{
    m_modeDebounceTimer = new QTimer(this);
    m_modeDebounceTimer->setSingleShot(true);
    connect(m_modeDebounceTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingRelativeMode != m_relativeMode) {
            applyRelativeMouseMode(m_pendingRelativeMode);
            m_modeDebounceTimer->start(kModeDebounceMs);
        }
    });
}

void SpiceView::sendPointerPosition(int vmX, int vmY, int buttonMask)
{
    if (m_client)
        m_client->sendMousePosition(vmX, vmY, currentFrame().width(), currentFrame().height(), buttonMask);
}

namespace
{
int spiceButtonId(RemoteDisplayView::PointerButton button)
{
    switch (button) {
    case RemoteDisplayView::PointerButton::Left:
        return SPICE_MOUSE_BUTTON_LEFT;
    case RemoteDisplayView::PointerButton::Middle:
        return SPICE_MOUSE_BUTTON_MIDDLE;
    case RemoteDisplayView::PointerButton::Right:
        return SPICE_MOUSE_BUTTON_RIGHT;
    }
    return SPICE_MOUSE_BUTTON_LEFT;
}
} // namespace

void SpiceView::sendButtonPress(PointerButton button, int buttonMask)
{
    if (m_client)
        m_client->sendMouseButtonPress(spiceButtonId(button), buttonMask);
}

void SpiceView::sendButtonRelease(PointerButton button, int buttonMask)
{
    if (m_client)
        m_client->sendMouseButtonRelease(spiceButtonId(button), buttonMask);
}

void SpiceView::sendWheelClick(bool up, int buttonMask)
{
    if (!m_client)
        return;
    // SPICE 协议没有专门的"滚轮"消息——滚轮被建模成两个虚拟按键
    // (SPICE_MOUSE_BUTTON_UP/DOWN)，每一格都是"按下立刻松开"，不是持续
    // 按住。累加/取整逻辑在基类 wheelEvent() 里已经做了，这里只管发送
    // 已经确定的"这一格该发哪个方向"。
    const int spiceButton = up ? SPICE_MOUSE_BUTTON_UP : SPICE_MOUSE_BUTTON_DOWN;
    m_client->sendMouseButtonPress(spiceButton, buttonMask);
    m_client->sendMouseButtonRelease(spiceButton, buttonMask);
}

QPoint SpiceView::cursorOverlayPosition() const
{
    if (m_relativeMode) {
        // 相对模式下指针位置来自服务端推送(setCursorPosition())，不是
        // 本地物理鼠标坐标——本地指针这时候一直被强制挪在窗口中心附近。
        return vmToWidgetCoords(m_relativeCursorVmPos);
    }
    return RemoteDisplayView::cursorOverlayPosition();
}

bool SpiceView::cursorOverlayVisible() const
{
    if (m_relativeMode) {
        // 相对模式下鼠标已经被这个 widget 独占抓取，"指针是否还在 widget
        // 范围内"这个概念不适用，不看 mouseInside()。
        return cursorShapeVisible();
    }
    return RemoteDisplayView::cursorOverlayVisible();
}

void SpiceView::paintOverlay(QPainter &painter)
{
    if (!m_relativeMode)
        return;
    // 相对模式下本地指针一直被抓取在这个窗口里，退出方式(Ctrl+Alt)不容易
    // 被第一次用的人猜到，加一个一直挂着的文字提示。
    painter.setPen(Qt::white);
    painter.setBrush(QColor(0, 0, 0, 160));
    const QString hint = tr("相对鼠标模式 · 按 Ctrl+Alt 退出");
    const QRect textRect = painter.fontMetrics().boundingRect(hint).adjusted(-8, -4, 8, 4);
    QRect badgeRect = textRect;
    badgeRect.moveTopLeft(QPoint(8, 8));
    painter.drawRect(badgeRect);
    painter.drawText(badgeRect, Qt::AlignCenter, hint);
}

void SpiceView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_relativeMode) {
        // 相对模式下 dx/dy 是"这次坐标 - 上一次坐标"，不依赖
        // QCursor::setPos() warp 是否真的生效——warp 只在指针快跑到 widget
        // 边缘时才触发(留够继续移动的空间)，不是每次移动都调用，既降低了
        // warp 频率，也避免"warp 没生效导致位移量持续累积误差"这类问题。
        const QPoint pos = event->position().toPoint();
        const int dx = pos.x() - m_relativeLastPos.x();
        const int dy = pos.y() - m_relativeLastPos.y();
        m_relativeLastPos = pos;
        if ((dx != 0 || dy != 0) && m_client)
            m_client->sendMouseMotion(dx, dy, currentButtonMask());

        constexpr int kRelativeEdgeMargin = 50;
        const QRect r = rect();
        if (pos.x() < kRelativeEdgeMargin || pos.x() > r.width() - kRelativeEdgeMargin ||
            pos.y() < kRelativeEdgeMargin || pos.y() > r.height() - kRelativeEdgeMargin) {
            const QPoint center = r.center();
            QCursor::setPos(mapToGlobal(center));
            m_relativeLastPos = center;
        }
        QWidget::mouseMoveEvent(event);
        return;
    }
    RemoteDisplayView::mouseMoveEvent(event);
}

void SpiceView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    // 跟随窗口大小自动调整虚拟机分辨率——SpiceClient::updateDisplayResolution()
    // 内部走 spice-client-glib 自带的 1 秒防抖，这里不用自己再包一层节流。
    // 宽高先各自往下取偶：部分虚拟机侧显示驱动/agent 对奇数分辨率处理不
    // 一致，取偶是更保守、兼容性更好的默认行为。
    // 设置页"远程桌面 · SPICE · 动态分辨率(agent)"开关——理由同上面剪贴板
    // 那处的注释，全局默认、现读 QSettings。
    if (m_client && QSettings().value(QStringLiteral("remoteDesktop/spiceDynamicResolution"), true).toBool())
        m_client->updateDisplayResolution(width() & ~1, height() & ~1);
}

void SpiceView::setCursorPosition(int vmX, int vmY)
{
    const QPoint oldVmPos = m_relativeCursorVmPos;
    m_relativeCursorVmPos = QPoint(vmX, vmY);
    if (!m_relativeMode)
        return;
    // 相对模式下服务端推送指针位置的频率基本跟本地鼠标移动同频(常常是
    // 每秒上百次)，只让 Qt 重绘"指针可能出现的区域"(旧位置∪新位置)，
    // 不是整个 widget——否则 paintEvent() 里整帧重绘的频率会远超画面本身
    // 的更新频率，在软件渲染路径下是肉眼可见的闪烁。
    if (cursorShapeVisible()) {
        // 精确的脏矩形本该用光标图案的实际尺寸+热点算，但那两个字段是
        // 基类私有状态，这里用一个固定的安全边距(足够覆盖常见光标尺寸)
        // 近似代替——多刷一点无所谓，比起对精度的追求，这里真正要保证的
        // 是"不要整帧重绘"，用固定边距完全能达到同样的目的。
        const QRect oldRect(vmToWidgetCoords(oldVmPos), QSize(1, 1));
        const QRect newRect(vmToWidgetCoords(m_relativeCursorVmPos), QSize(1, 1));
        update(oldRect.united(newRect).adjusted(-32, -32, 32, 32));
    } else {
        update();
    }
}

void SpiceView::setRelativeMouseMode(bool relative)
{
    m_pendingRelativeMode = relative;
    if (m_modeDebounceTimer->isActive()) {
        // 冷却窗口内——已经有一次切换动作刚执行过，这次先只更新目标值，
        // 等冷却结束由定时器的 timeout 统一决定要不要应用。
        return;
    }
    if (m_relativeMode == relative)
        return;
    applyRelativeMouseMode(relative);
    m_modeDebounceTimer->start(kModeDebounceMs);
}

void SpiceView::applyRelativeMouseMode(bool relative)
{
    m_relativeMode = relative;
    if (m_relativeMode) {
        // 进相对模式前先无条件清一次残留的按下状态——不管是绝对模式下没
        // 收尾的按键、还是这次抓取切换本身的副作用，保证发给虚拟机的按键
        // 状态是干净的 0，不会带着残留状态导致移动被当成拖动处理。
        forceReleaseHeldButtons();

        grabMouse();
        // grabMouse() 只抓指针，不抢键盘焦点——显式抢一次焦点，保证
        // Ctrl+Alt 退出手势的按键事件一定能送到这里的 keyPressEvent。
        setFocus(Qt::OtherFocusReason);

        const QPoint center = rect().center();
        QCursor::setPos(mapToGlobal(center));
        m_relativeLastPos = center;
    } else {
        releaseMouse();
    }
    update();
}

// ---------------------------------------------------------------------
// 键盘扫描码转换
// ---------------------------------------------------------------------
// Qt 在 Linux/X11(xcb 平台插件)下，QKeyEvent::nativeScanCode() 返回的是
// X11/XKB keycode。X11 keycode 相对 Linux evdev keycode 有一个固定的 +8
// 偏移(X11 的历史包袱，前 8 个 keycode 保留)。
//
// Linux evdev 的基础键盘区(1~88，对应 Esc、数字行、QWERTY 主字母区、小
// 键盘、F1~F12 等)跟 PC/AT Set-1(XT)扫描码在数值上完全一致——SPICE
// inputs channel 要的正好就是 Set-1 扫描码，所以对这部分按键直接
// `nativeScanCode() - 8` 就是可以发的扫描码，不需要查表。
//
// 方向键/Insert/Delete/Home/End/PageUp/PageDown/小键盘 Enter/右 Ctrl/右
// Alt 这些在 AT Set-1 里是"0xE0 前缀 + 单字节"的扩展扫描码，
// spice_inputs_channel_key_press() 的编码规则是"去掉 0xE0 前缀、剩下那个
// 字节跟 0x100 做或运算"。下表把 evdev keycode(= X11 keycode - 8)映射到
// 已经或过 0x100 的扩展扫描码。
namespace
{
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
#endif

// PC/AT Set-1 扫描码：Tab 与左 Shift。Shift+Tab 在 Qt 里被归一成 Key_Backtab
// （Shift 修饰位被清掉），而 SPICE 这边修饰键是单独发的，所以这两个码要自己合成
// 一对按下/松开——见 keyPressEvent()。
constexpr quint32 kScancodeTab = 0x0F;
constexpr quint32 kScancodeShiftLeft = 0x2A;

// 这次按键要发给 inputs channel 的扫描码，0 表示不认识、不发。
quint32 spiceScancodeForEvent(const QKeyEvent *event)
{
#ifdef Q_OS_WIN
    // Windows 上 nativeScanCode() 取的是 WM_KEYDOWN lParam 的扫描码位段(Qt 用
    // 0x1FF 掩码)：低 8 位是 Set-1 扫描码，第 8 位是"扩展键"标志——正好就是
    // spice_inputs_channel_key_press() 要的"去掉 0xE0 前缀、或上 0x100"编码，
    // 不用换算。跟 rdp/rdpview.cpp 的 Windows 分支同一个结论。
    //
    // 上面那套"减 8 再查 evdev 表"是 X11 的规则，原样搬到 Windows 上每个键都会
    // 错位：按 A(0x1E) 会发出 0x16，也就是 U。
    return event->nativeScanCode() & 0x1FF;
#else
    const quint32 x11Keycode = event->nativeScanCode();
    const quint32 xtScancode = x11Keycode - 8;
    if (xtScancode >= 1 && xtScancode <= kBaseScancodeMax)
        return xtScancode;
    return extendedScancodeForEvdevKeycode(xtScancode);
#endif
}
} // namespace

void SpiceView::keyPressEvent(QKeyEvent *event)
{
    if (handleCaptureToggleKey(event)) {
        // Ctrl+Alt+Enter 切抓取状态的同时，如果正处在相对鼠标模式，也要
        // 一并退出——两者语义上都是"把键鼠还给本地"，只解开一个会让另
        // 一个状态卡着(比如抓取已经释放了，但相对模式没退，鼠标还是被
        // 相对模式那套逻辑攥着)。
        if (m_relativeMode && !isCaptured() && m_client)
            m_client->requestMouseMode(false);
        return;
    }

    if (m_relativeMode && (event->modifiers() & Qt::ControlModifier) &&
        (event->modifiers() & Qt::AltModifier)) {
        // 相对模式的退出手势(任意 Ctrl+Alt+按键，不要求一定是 Enter)——
        // 直接消费掉，不转发给虚拟机。真正切回绝对模式要等
        // SpiceClient::mouseModeChanged 信号确认之后由
        // setRelativeMouseMode() 触发，这里只负责发请求；同时把抓取状态
        // 也释放掉，不然快捷键透传逻辑会以为还在抓取，键盘透传不受相对
        // 模式退出这件事影响，两个状态得一起收。
        releaseCapture();
        if (m_client)
            m_client->requestMouseMode(false);
        return;
    }

    if (handleCtrlAltDeleteKey(event))
        return;

    if (event->isAutoRepeat()) {
        // 不转发按键自动重复，只发首次按下/松开。
        return;
    }

    if (event->key() == Qt::Key_Backtab) {
        // Shift+Tab：同 RdpView——Qt 把 Shift 修饰位清掉了，而 SPICE 这边修饰
        // 键是单独发的，不补的话远端收到的是裸 Tab。
        if (m_client) {
            m_client->sendKeyPress(kScancodeShiftLeft);
            m_client->sendKeyPress(kScancodeTab);
            m_backtabSynthesized = true;
        }
        return;
    }

    const quint32 scancode = spiceScancodeForEvent(event);
    if (scancode != 0 && m_client)
        m_client->sendKeyPress(scancode);
    // 不调用 QWidget::keyPressEvent，避免这个按键被本地当成 Tab/快捷键处理掉。
}

void SpiceView::keyReleaseEvent(QKeyEvent *event)
{
    if (event->isAutoRepeat())
        return;

    if (event->key() == Qt::Key_Backtab && m_backtabSynthesized) {
        m_backtabSynthesized = false;
        if (m_client) {
            m_client->sendKeyRelease(kScancodeTab);
            m_client->sendKeyRelease(kScancodeShiftLeft);
        }
        return;
    }

    const quint32 scancode = spiceScancodeForEvent(event);
    if (scancode != 0 && m_client)
        m_client->sendKeyRelease(scancode);
}

void SpiceView::sendCtrlAltDelete()
{
    if (!m_client)
        return;
    // 标准 Ctrl+Alt+Del 组合的 PC/AT Set-1 扫描码，跟 rdpview.cpp
    // sendCtrlAltDelete() 是同一套值(两边共用同一份 extendedScancodeForEvdevKeycode()
    // 风格的扩展码约定)：左 Ctrl(0x1D)、左 Alt(0x38)、Delete(扩展扫描码
    // 0x53|0x100)，按下顺序 Ctrl→Alt→Del，松开顺序反过来。
    m_client->sendKeyPress(0x1D);
    m_client->sendKeyPress(0x38);
    m_client->sendKeyPress(0x53 | 0x100);
    m_client->sendKeyRelease(0x53 | 0x100);
    m_client->sendKeyRelease(0x38);
    m_client->sendKeyRelease(0x1D);
}
