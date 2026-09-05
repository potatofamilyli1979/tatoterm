#include "titlebar.h"

#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QToolButton>
#include <QWindow>

namespace {
const char *kWindowButtonStyle =
    "QToolButton {"
    "  color: #e8e8e8;"
    "  background: transparent;"
    "  border: none;"
    "  padding: 4px 12px;"
    "}"
    "QToolButton:hover { background: rgba(255,255,255,40); }"
    "QToolButton:pressed { background: rgba(255,255,255,70); }";
const char *kCloseButtonStyle =
    "QToolButton {"
    "  color: #e8e8e8;"
    "  background: transparent;"
    "  border: none;"
    "  padding: 4px 12px;"
    "}"
    "QToolButton:hover { background: #e81123; }"
    "QToolButton:pressed { background: #f1707a; }";
} // namespace

TitleBar::TitleBar(QWidget *parent) : QWidget(parent)
{
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral("TitleBar { background: #202020; }"));
    setFixedHeight(36);
    // 排查"从窗口边缘移进标题栏,鼠标指针还停在双向箭头样式"这个问题时
    // 加的:根因不是哪里"卡住不放"了,是很基础的 Qt 光标继承规则——鼠标
    // 悬停在窗口最外一圈(kResizeMargin 那圈)时,MainWindow 会调
    // setCursor() 把自己的光标设成双向箭头;鼠标从那圈继续往里移动、进入
    // TitleBar 这个子 widget 范围之后,事件正常转给了 TitleBar(MainWindow
    // 因此不会再收到这之后的 move 事件),但 MainWindow 身上那个"双向箭头"
    // 状态没人告诉它该清掉了。这时候如果 TitleBar 自己没有显式设置过
    // 光标,Qt 的规则是"沿父级链往上找第一个设置过光标的 widget,显示它的
    // 光标"——于是就直接把 MainWindow 身上那个没清掉的双向箭头"借"过来
    // 显示了,看起来像是"卡住了",其实只是没人在 TitleBar 自己身上明确
    // 设过一个光标去挡住这种继承。这里显式设成箭头光标,从根上堵住这个
    // 继承路径,不管 MainWindow 自己那边光标状态如何,悬停在标题栏上始终
    // 是箭头。
    setCursor(Qt::ArrowCursor);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 0, 0);
    layout->setSpacing(0);

    m_titleLabel = new QLabel(this);
    m_titleLabel->setStyleSheet(QStringLiteral("color: #cfcfcf;"));
    layout->addWidget(m_titleLabel);

    layout->addStretch(1);

    m_toolbar = new ActionToolbar(this);
    connect(m_toolbar, &ActionToolbar::sendKeyComboRequested, this,
            &TitleBar::sendKeyComboRequested);
    connect(m_toolbar, &ActionToolbar::usbRedirectRequested, this,
            &TitleBar::usbRedirectRequested);
    connect(m_toolbar, &ActionToolbar::sharedFolderRequested, this,
            &TitleBar::sharedFolderRequested);
    connect(m_toolbar, &ActionToolbar::screenshotRequested, this, &TitleBar::screenshotRequested);
    connect(m_toolbar, &ActionToolbar::relativeMouseModeRequested, this,
            &TitleBar::relativeMouseModeRequested);
    connect(m_toolbar, &ActionToolbar::fullscreenToggleRequested, this,
            &TitleBar::fullscreenToggleRequested);
    layout->addWidget(m_toolbar);

    layout->addSpacing(8);

    auto *minimizeButton = new QToolButton(this);
    minimizeButton->setText(QStringLiteral("—"));
    minimizeButton->setStyleSheet(kWindowButtonStyle);
    connect(minimizeButton, &QToolButton::clicked, this, &TitleBar::minimizeRequested);
    layout->addWidget(minimizeButton);

    m_maximizeButton = new QToolButton(this);
    m_maximizeButton->setText(QStringLiteral("▢"));
    m_maximizeButton->setStyleSheet(kWindowButtonStyle);
    connect(m_maximizeButton, &QToolButton::clicked, this, &TitleBar::maximizeRestoreRequested);
    layout->addWidget(m_maximizeButton);

    auto *closeButton = new QToolButton(this);
    closeButton->setText(QStringLiteral("✕"));
    closeButton->setStyleSheet(kCloseButtonStyle);
    connect(closeButton, &QToolButton::clicked, this, &TitleBar::closeRequested);
    layout->addWidget(closeButton);
}

void TitleBar::setTitleText(const QString &text)
{
    m_titleLabel->setText(text);
}

void TitleBar::setFullscreenState(bool isFullscreen)
{
    m_toolbar->setFullscreenState(isFullscreen);
}

void TitleBar::setMaximizedState(bool isMaximized)
{
    m_isMaximized = isMaximized;
    m_maximizeButton->setText(isMaximized ? QStringLiteral("❐") : QStringLiteral("▢"));
    m_maximizeButton->setToolTip(isMaximized ? QStringLiteral("向下还原") : QStringLiteral("最大化"));
}

void TitleBar::mousePressEvent(QMouseEvent *event)
{
    // 只有点在标题栏空白区域(不是点在按钮上)才触发拖动——按钮自己会先
    // 吃掉点在它们身上的事件,这里能收到 press 说明确实点在空白处。
    if (event->button() == Qt::LeftButton) {
        // 优先走系统级的交互式移动——见 titlebar.h 顶部注释里"这次返工"的
        // 完整前因后果:上一版手动算位移调 window()->move() 的方式,已经
        // 用真实日志证实在这台机器上根本不会真正移动窗口(Qt 自己的
        // pos() 读回来虽然自洽,但窗口在屏幕上纹丝不动),原因是这个
        // 桌面环境不支持客户端指定绝对坐标这种操作。
        QWindow *win = window()->windowHandle();
        if (win != nullptr && win->startSystemMove()) {
            qDebug() << "[titlebar] mousePress -> startSystemMove() 已接管";
            event->accept();
            return;
        }

        // 退回到手动追踪位移(只有 startSystemMove() 不可用时才会走到
        // 这里,比如 windowHandle() 还没建立好)。记录下开始拖动那一刻的
        // 鼠标全局坐标和窗口当前位置,后续 mouseMoveEvent 里用两者的差值
        // 算新的窗口位置。
        m_dragging = true;
        m_dragStartGlobalPos = event->globalPos();
        m_dragStartWindowPos = window()->pos();
        qDebug() << "[titlebar] mousePress(startSystemMove 不可用,手动拖动兜底) globalPos="
                 << event->globalPos() << "windowPos=" << m_dragStartWindowPos;
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TitleBar::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        const QPoint delta = event->globalPos() - m_dragStartGlobalPos;
        const QPoint target = m_dragStartWindowPos + delta;
        window()->move(target);
        // 诊断日志:调用 move() 之后立刻回读 window()->pos()——两者一致
        // 说明 Qt 这边确实把新位置设进去了,窗口视觉上却没动的话,基本可以
        // 排除是这段代码逻辑算错了,大概率是合成器/窗口管理器没有真的
        // 应用这次移动请求(跟之前 mainwindow.cpp 排查缩放问题时同一种
        // 诊断思路:先确认"我们这边有没有正确发出这个请求",再判断"对方
        // 有没有听")。只在 target 变化时打,不然拖拽过程中会刷屏。
        static QPoint lastLoggedTarget;
        if (target != lastLoggedTarget) {
            lastLoggedTarget = target;
            qDebug() << "[titlebar] mouseMove(dragging) target=" << target
                     << "actualPosAfterMove=" << window()->pos();
        }
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void TitleBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        qDebug() << "[titlebar] mouseRelease finalWindowPos=" << window()->pos();
        m_dragging = false;
    }
    QWidget::mouseReleaseEvent(event);
}

void TitleBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        emit maximizeRestoreRequested();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
