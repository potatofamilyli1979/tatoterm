#include "remotedisplay/remotedisplayview.h"

#include <QEnterEvent>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

#include "app/shortcutregistry.h"
#include "style/theme.h"

RemoteDisplayView::RemoteDisplayView(QWidget *parent) : QWidget(parent)
{
    // 纯粹是命名对齐设计稿(assets/qss/tatoterm-light.qss 的 #RemoteHost)，
    // 视觉上没有实际效果——WA_NoSystemBackground 已经关掉了 Qt 的自动填色，
    // 背景 100% 由下面 paintEvent() 自己画(fillRect(Qt::black)兜底或画
    // 实际帧)，QSS 的 background 声明在这个 widget 上不会生效。
    setObjectName(QStringLiteral("RemoteHost"));
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_NoSystemBackground);
    setMinimumSize(320, 240);
    // 本地系统箭头指针本来就会悬停在这个 widget 上方——不隐藏的话会跟
    // paintEvent 里叠加画的那份远端指针重叠，看起来像两个指针。
    setCursor(Qt::BlankCursor);

    m_grabWatchdog = new QTimer(this);
    m_grabWatchdog->setSingleShot(true);
    connect(m_grabWatchdog, &QTimer::timeout, this, &RemoteDisplayView::forceReleaseHeldButtons);

    // 会话结束提示条(见头文件 showEndedBar() 的注释)。用布局把它钉在底部，
    // 而不是在 resizeEvent 里手算位置——SpiceView 等子类重写 resizeEvent 时调的是
    // QWidget::resizeEvent，基类这里的 resizeEvent 根本不会被调到；布局由
    // QApplication 在分发 Resize 事件时直接驱动，不依赖任何一层的 resizeEvent。
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addStretch(1);
    m_endedBar = new QWidget(this);
    m_endedBar->setObjectName(QStringLiteral("SessionEndedBar"));
    // 画面上把系统指针藏掉了(见上面)，提示条上得换回箭头，不然按钮点不准。
    m_endedBar->setCursor(Qt::ArrowCursor);
    auto *barLayout = new QHBoxLayout(m_endedBar);
    barLayout->setContentsMargins(theme::kSpace4(), theme::kSpace2(), theme::kSpace4(), theme::kSpace2());
    barLayout->setSpacing(theme::kSpace3());
    m_endedLabel = new QLabel(m_endedBar);
    m_endedLabel->setWordWrap(true);
    barLayout->addWidget(m_endedLabel, 1);
    auto *reconnectButton = new QPushButton(tr("重连"), m_endedBar);
    theme::styleButton(reconnectButton, theme::ButtonVariant::Primary);
    connect(reconnectButton, &QPushButton::clicked, this, &RemoteDisplayView::reconnectRequested);
    barLayout->addWidget(reconnectButton);
    auto *closeButton = new QPushButton(tr("关闭"), m_endedBar);
    theme::styleButton(closeButton, theme::ButtonVariant::Ghost);
    connect(closeButton, &QPushButton::clicked, this, &RemoteDisplayView::closeRequested);
    barLayout->addWidget(closeButton);
    m_endedBar->hide();
    layout->addWidget(m_endedBar);
}

void RemoteDisplayView::setFrame(const QImage &frame)
{
    m_frame = frame;
    // 暂停期间照常收帧（连接不断、协议状态不能落后），只是不重绘。切回来
    // 时画最后这一帧就够了，中间那些反正也没人看见。
    if (m_renderingPaused) {
        m_framePendingWhilePaused = true;
        return;
    }
    update();
}

void RemoteDisplayView::setScaleMode(ScaleMode mode)
{
    if (m_scaleMode == mode)
        return;
    m_scaleMode = mode;
    update();
    emit scaleModeChanged(mode);
}

void RemoteDisplayView::setRenderingPaused(bool paused)
{
    if (m_renderingPaused == paused)
        return;
    m_renderingPaused = paused;
    if (!paused && m_framePendingWhilePaused) {
        m_framePendingWhilePaused = false;
        update();
    }
}

void RemoteDisplayView::applyDisplaySettings()
{
    QSettings settings;
    const QString scale = settings.value(QStringLiteral("remoteDesktop/scaleMode"),
                                          QStringLiteral("stretch")).toString();
    setScaleMode(scale == QStringLiteral("actual")      ? ScaleMode::Actual
                 : scale == QStringLiteral("keepAspect") ? ScaleMode::KeepAspect
                                                         : ScaleMode::Stretch);
    setCaptureMode(settings.value(QStringLiteral("remoteDesktop/captureMode"),
                                   QStringLiteral("onFocus")).toString()
                           == QStringLiteral("fullscreenOnly")
                       ? CaptureMode::FullscreenOnly
                       : CaptureMode::OnFocus);
}

QRect RemoteDisplayView::frameRect() const
{
    if (m_frame.isNull() || width() <= 0 || height() <= 0)
        return rect();
    switch (m_scaleMode) {
    case ScaleMode::Actual: {
        // 按远端原始像素画，居中。画面比窗口大时就是裁掉——这一版不做滚动，
        // 加滚动条要连带处理坐标换算和抓取，属于单独一件事。
        const QSize s = m_frame.size();
        return QRect(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s);
    }
    case ScaleMode::KeepAspect: {
        QSize s = m_frame.size();
        s.scale(size(), Qt::KeepAspectRatio);
        return QRect(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s);
    }
    case ScaleMode::Stretch:
        break;
    }
    return rect();
}

void RemoteDisplayView::setCursorShape(const QImage &image, int hotspotX, int hotspotY)
{
    m_cursorImage = image;
    m_cursorHotspot = QPoint(hotspotX, hotspotY);
    m_cursorVisible = true;
    if (cursorOverlayVisible())
        update();
}

void RemoteDisplayView::setCursorHidden()
{
    m_cursorVisible = false;
    update();
}

void RemoteDisplayView::showEndedBar(const QString &message)
{
    m_endedLabel->setText(message);
    m_endedBar->show();
}

void RemoteDisplayView::hideEndedBar()
{
    m_endedBar->hide();
}

void RemoteDisplayView::setCaptured(bool captured)
{
    if (m_captured == captured)
        return;
    m_captured = captured;
    emit captureChanged(m_captured);
}

void RemoteDisplayView::releaseCapture()
{
    setCaptured(false);
}

bool RemoteDisplayView::handleCaptureToggleKey(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return && (event->modifiers() & Qt::ControlModifier) &&
        (event->modifiers() & Qt::AltModifier)) {
        setCaptured(!m_captured);
        return true;
    }
    return false;
}

bool RemoteDisplayView::handleCtrlAltDeleteKey(QKeyEvent *event)
{
    if (event->key() == Qt::Key_End && (event->modifiers() & Qt::ControlModifier) &&
        (event->modifiers() & Qt::AltModifier)) {
        sendCtrlAltDelete();
        return true;
    }
    return false;
}

bool RemoteDisplayView::event(QEvent *event)
{
    // 抓取期间把 ShortcutOverride 吃掉(全屏切换那个组合除外)，Qt 就不会把
    // 这次按键当成本地 QShortcut 处理，会正常走到 keyPressEvent()——交互
    // 规格"远程桌面 tab 激活且键鼠已抓取时，除 Ctrl+Alt+Enter、全屏切换外
    // 全部透传，包括 Ctrl+⇧ 与 Ctrl+数字"。Ctrl+Alt+Enter/End 本身不需要在
    // 这里特殊放行，它们没有注册成本地 QShortcut，本来就不会触发
    // ShortcutOverride，会自然走到 keyPressEvent() 里被
    // handleCaptureToggleKey()/handleCtrlAltDeleteKey() 处理掉。
    //
    // 全屏切换这个组合现读 ShortcutRegistry(window.fullscreenToggle)而不是
    // 硬编码 Qt::Key_F11——这是这一轮唯一允许改键的窗口级动作，用户如果把
    // 它从 F11 改绑到别的组合，这里必须跟 ShortcutRouter 里真正生效的组合
    // 保持一致，否则改完键之后全屏切换会在抓取状态下被这里直接吃掉、
    // 转发不到 keyPressEvent()，表现得像"改键改坏了"。
    if (m_captured && event->type() == QEvent::ShortcutOverride) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const QKeySequence pressed(keyEvent->keyCombination());
        const QKeySequence fullscreenToggle =
            ShortcutRegistry::instance().current(QStringLiteral("window.fullscreenToggle"));
        if (pressed != fullscreenToggle) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

bool RemoteDisplayView::focusNextPrevChild(bool)
{
    // Tab / Shift+Tab 留给会话内容，不参与本地的焦点切换——为什么必须在这一层
    // 堵（而不是在 keyPressEvent 里）见头文件。
    return false;
}

void RemoteDisplayView::focusInEvent(QFocusEvent *event)
{
    QWidget::focusInEvent(event);
    // "仅全屏时"模式下，窗口化的时候不抓——本地的 Ctrl+0/Ctrl+Tab 这些还
    // 归本地用；进了全屏反正也没有别的东西要用快捷键，再全部透传给远端。
    if (m_captureMode == CaptureMode::FullscreenOnly && (window() == nullptr || !window()->isFullScreen()))
        return;
    setCaptured(true);
}

void RemoteDisplayView::handleWindowFullscreenChanged()
{
    // "仅全屏时"模式下，全屏状态本身就是抓取的开关；进全屏时如果焦点已经
    // 在这个 widget 上，不会再来一次 focusInEvent，得在这里补上。
    if (m_captureMode != CaptureMode::FullscreenOnly)
        return;
    const bool fullscreen = window() != nullptr && window()->isFullScreen();
    if (!fullscreen)
        releaseCapture();
    else if (hasFocus())
        setCaptured(true);
}

void RemoteDisplayView::focusOutEvent(QFocusEvent *event)
{
    QWidget::focusOutEvent(event);
    if (event->reason() == Qt::ActiveWindowFocusReason) {
        // ActiveWindowFocusReason 常常是整个顶层窗口瞬间失活又几乎立刻
        // 重新激活导致的一次性抖动(gdb 加临时日志抓到过真实序列：SPICE
        // 连上后几乎立刻一次 focusIn 紧跟着一次这个 reason 的 focusOut)，
        // 直接调用 setCaptured(false) 会让状态栏"已抓取"提示一闪而过。
        //
        // 之前试过直接 return、完全不处理这次 focusOut——那样更糟：这个
        // 事件本身不可取消(不能阻止 Qt 真的把焦点转移走)，只是不更新
        // m_captured 的话，m_captured 会跟 Qt 真实的 hasFocus() 状态脱节
        // (m_captured 还留着 true，但这个 widget 其实已经没有焦点了)。
        // 之后哪怕真的重新 focusIn 一次，setCaptured(true) 里"值没变就不
        // emit"的判断会把这次更新直接吞掉，状态栏永远收不到新信号——
        // 这就是"点了 titlebar 之后提示彻底不出现了"的真正原因。
        //
        // 正确做法是延后一点再用 hasFocus() 查真实状态，不是跳过不管：
        // 如果这段时间内窗口真的重新激活、焦点也确实还回来了(抖动的情况)，
        // hasFocus() 会是 true，不用改 m_captured；如果这段时间过去了
        // 还是没有焦点(真的失焦了)，才追上去把 m_captured 也变成 false，
        // 两边状态最终总能收敛一致，不会卡住。
        QPointer<RemoteDisplayView> guard(this);
        QTimer::singleShot(50, this, [guard]() {
            if (guard && !guard->hasFocus())
                guard->setCaptured(false);
        });
        return;
    }
    setCaptured(false);
}

QPoint RemoteDisplayView::cursorOverlayPosition() const
{
    return m_localMousePos;
}

bool RemoteDisplayView::cursorOverlayVisible() const
{
    return m_cursorVisible && m_mouseInside;
}

void RemoteDisplayView::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    if (m_frame.isNull()) {
        // 失败原因不再画在这里，改由底部提示条显示(见 showEndedBar())。
        painter.fillRect(rect(), Qt::black);
    } else {
        // 画面占的矩形由 frameRect() 统一决定，widgetToVmCoords() 换算鼠标
        // 坐标走的是同一个矩形——两边必须一致，不然画面和点击位置会对不上。
        const QRect target = frameRect();
        if (target != rect())
            painter.fillRect(rect(), Qt::black); // 留黑边/裁切模式下露出来的部分
        // 「保持比例」或窗口大于远端分辨率时会缩放 framebuffer；Qt 默认不做
        // 平滑缩放，2x HiDPI 下文字会呈块状。开平滑至少避免最近邻的硬边，
        // 但真正清晰仍要 1:1 物理分辨率（见设置页的分辨率选项）。
        if (target.size() != m_frame.size())
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(target, m_frame);
    }

    if (cursorOverlayVisible() && !m_cursorImage.isNull())
        painter.drawImage(cursorOverlayPosition() - m_cursorHotspot, m_cursorImage);

    paintOverlay(painter);
}

QPoint RemoteDisplayView::widgetToVmCoords(const QPoint &widgetPos) const
{
    if (m_frame.isNull() || width() <= 0 || height() <= 0)
        return widgetPos;
    const QRect target = frameRect();
    if (target.width() <= 0 || target.height() <= 0)
        return widgetPos;
    const double sx = static_cast<double>(m_frame.width()) / target.width();
    const double sy = static_cast<double>(m_frame.height()) / target.height();
    QPoint scaled(static_cast<int>((widgetPos.x() - target.x()) * sx),
                  static_cast<int>((widgetPos.y() - target.y()) * sy));
    // 夹到合法范围——Qt 的隐式抓取下，鼠标按下后即使指针移出 widget 范围
    // (拖到标题栏/窗口外)，move/release 事件依然会送到这里，坐标可能是
    // 负数或远超 width()/height()，只夹住发出去的坐标值，事件本身照常
    // 转发(尤其是 release，不能因为越界就丢弃，那样会重新引入"远端按键
    // 没释放"的问题)。
    scaled.setX(qBound(0, scaled.x(), m_frame.width() - 1));
    scaled.setY(qBound(0, scaled.y(), m_frame.height() - 1));
    return scaled;
}

QPoint RemoteDisplayView::vmToWidgetCoords(const QPoint &vmPos) const
{
    if (m_frame.isNull() || m_frame.width() <= 0 || m_frame.height() <= 0)
        return vmPos;
    const QRect target = frameRect();
    const double sx = static_cast<double>(target.width()) / m_frame.width();
    const double sy = static_cast<double>(target.height()) / m_frame.height();
    return QPoint(target.x() + static_cast<int>(vmPos.x() * sx),
                  target.y() + static_cast<int>(vmPos.y() * sy));
}

void RemoteDisplayView::mouseMoveEvent(QMouseEvent *event)
{
    m_localMousePos = event->position().toPoint();
    if (m_cursorVisible)
        update();

    if (m_buttonMask != 0)
        m_grabWatchdog->start(kGrabWatchdogMs);

    // 节流只影响"发给远端"的频率，不影响本地指针叠加的跟手感(上面那个
    // update() 不受这个限制)。
    const bool shouldSend =
        !m_positionThrottle.isValid() || m_positionThrottle.elapsed() >= kPositionThrottleMs;
    if (shouldSend) {
        const QPoint vmPos = widgetToVmCoords(m_localMousePos);
        sendPointerPosition(vmPos.x(), vmPos.y(), m_buttonMask);
        m_positionThrottle.restart();
    }
    QWidget::mouseMoveEvent(event);
}

bool RemoteDisplayView::mapQtButton(Qt::MouseButton qtButton, PointerButton *button, int *maskBit)
{
    switch (qtButton) {
    case Qt::LeftButton:
        *button = PointerButton::Left;
        *maskBit = 0x1;
        return true;
    case Qt::MiddleButton:
        *button = PointerButton::Middle;
        *maskBit = 0x2;
        return true;
    case Qt::RightButton:
        *button = PointerButton::Right;
        *maskBit = 0x4;
        return true;
    default:
        return false;
    }
}

void RemoteDisplayView::mousePressEvent(QMouseEvent *event)
{
    setFocus(Qt::MouseFocusReason);

    PointerButton button;
    int maskBit = 0;
    if (mapQtButton(event->button(), &button, &maskBit)) {
        const bool wasIdle = (m_buttonMask == 0);
        m_buttonMask |= maskBit;
        // 只在"之前没有任何按键按下"到"现在有按键按下"这个瞬间抓取一次，
        // 后续嵌套按下别的按键不重复抓取。子类正维持独立抓取会话时
        // (isExclusiveGrabActive())避让，不跟它打架。
        if (wasIdle && !m_mouseGrabbed && !isExclusiveGrabActive()) {
            grabMouse();
            m_mouseGrabbed = true;
        }
        m_grabWatchdog->start(kGrabWatchdogMs);
        sendButtonPress(button, m_buttonMask);
    }
    QWidget::mousePressEvent(event);
}

void RemoteDisplayView::mouseReleaseEvent(QMouseEvent *event)
{
    PointerButton button;
    int maskBit = 0;
    if (mapQtButton(event->button(), &button, &maskBit)) {
        m_buttonMask &= ~maskBit;
        sendButtonRelease(button, m_buttonMask);
        // 只有清掉这一位之后确实变成 0 才释放抓取——嵌套多键按下/松开的
        // 顺序才不会提前释放掉抓取。
        if (m_buttonMask == 0 && m_mouseGrabbed && !isExclusiveGrabActive()) {
            releaseMouse();
            m_mouseGrabbed = false;
            m_grabWatchdog->stop();
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void RemoteDisplayView::enterEvent(QEnterEvent *event)
{
    m_mouseInside = true;
    if (m_cursorVisible)
        update();
    QWidget::enterEvent(event);
}

void RemoteDisplayView::leaveEvent(QEvent *event)
{
    m_mouseInside = false;
    update(); // 离开 widget 范围之后不应该继续显示叠加的指针
    QWidget::leaveEvent(event);
}

void RemoteDisplayView::wheelEvent(QWheelEvent *event)
{
    m_wheelAccumY += event->angleDelta().y();
    while (std::abs(m_wheelAccumY) >= kWheelStep) {
        if (m_wheelAccumY > 0) {
            sendWheelClick(true, m_buttonMask);
            m_wheelAccumY -= kWheelStep;
        } else {
            sendWheelClick(false, m_buttonMask);
            m_wheelAccumY += kWheelStep;
        }
    }
    event->accept();
}

void RemoteDisplayView::forceReleaseHeldButtons()
{
    if (m_buttonMask == 0)
        return;

    struct Entry
    {
        PointerButton button;
        int maskBit;
    };
    static const Entry kEntries[] = {
        {PointerButton::Left, 0x1},
        {PointerButton::Middle, 0x2},
        {PointerButton::Right, 0x4},
    };
    for (const Entry &e : kEntries) {
        if (m_buttonMask & e.maskBit) {
            m_buttonMask &= ~e.maskBit;
            sendButtonRelease(e.button, m_buttonMask);
        }
    }
    m_buttonMask = 0;

    if (m_mouseGrabbed) {
        releaseMouse();
        m_mouseGrabbed = false;
    }
    m_grabWatchdog->stop();
}
