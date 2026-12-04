#include "app/topbar.h"
#include "app/windowcontrolbutton.h"

#include <QHBoxLayout>
#include <QMouseEvent>
#include <QToolButton>
#include <QWindow>

#include "app/tabbar.h"
#include "style/theme.h"

TopBar::TopBar(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_StyledBackground, true);
    // 背景/边框交给 assets/qss/tatoterm-light.qss 的 #TitleBar 规则；三个
    // 窗口控制按钮是 WindowControlButton 自绘的（不依赖文字/调色板组）。
    setObjectName(QStringLiteral("TitleBar"));
    setFixedHeight(theme::kTopBarHeight);
    setMouseTracking(true);
    // 显式设过光标，堵住从窗口边缘缩放热区(SessionWindow::edgeAt())移进
    // 顶栏时继承双向箭头光标的问题——同一个坑 cmcc-spice-poc 的 TitleBar
    // 已经踩过一次，见那边的注释。
    setCursor(Qt::ArrowCursor);

    auto *layout = new QHBoxLayout(this);
    // 连接 tab 贴窗口左边缘：不留左边距，tab 自己的 kHPad 已经给了 logo
    // 和字标足够的内边距。
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // 品牌 logo 不再单独占一个坑位——它已经并进连接 tab，画在 "TATOTERM"
    // 字标左边（见 TabItem::paintEvent() 的 Connection 分支）。这样左上角
    // 从"logo + 一段空白 + tab"变成"一个带 logo 的 tab"，省出一截标题栏宽度。
    m_tabBar = new TabBar(this);
    layout->addWidget(m_tabBar);

    // 可拖拽空白区：这段 stretch 没有任何子 widget 占用，鼠标事件会落到
    // TopBar 自己身上，由下面的 mousePressEvent 发起 startSystemMove()。
    layout->addStretch(1);

    auto *minimizeButton = new WindowControlButton(WindowControlButton::Glyph::Minimize, this);
    connect(minimizeButton, &QToolButton::clicked, this, &TopBar::minimizeRequested);
    layout->addWidget(minimizeButton);

    m_maximizeButton = new WindowControlButton(WindowControlButton::Glyph::Maximize, this);
    connect(m_maximizeButton, &QToolButton::clicked, this, &TopBar::maximizeRestoreRequested);
    layout->addWidget(m_maximizeButton);

    auto *closeButton = new WindowControlButton(WindowControlButton::Glyph::Close, this);
    connect(closeButton, &QToolButton::clicked, this, &TopBar::closeRequested);
    layout->addWidget(closeButton);
    layout->addSpacing(theme::kSpace2());
}

void TopBar::setMaximizedState(bool isMaximized)
{
    m_maximizeButton->setGlyph(isMaximized ? WindowControlButton::Glyph::Restore
                                           : WindowControlButton::Glyph::Maximize);
}

// 窗口拖动的实现和踩坑记录完整照搬自 cmcc-spice-poc 的 TitleBar
// (../../cmcc-spice-poc/src/titlebar.cpp)：原生 Wayland 下 QWidget::move()
// 会让 Qt 自己以为移动成功(pos() 读回来自洽)，但窗口实际纹丝不动，唯一
// 真正生效的方式是 QWindow::startSystemMove() 把移动操作交给合成器接管；
// 手动追踪位移只作为它不可用时(比如 windowHandle() 还没建立好)的兜底。
void TopBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        QWindow *win = window()->windowHandle();
        if (win != nullptr && win->startSystemMove()) {
            event->accept();
            return;
        }
        m_dragging = true;
        m_dragStartGlobalPos = event->globalPosition().toPoint();
        m_dragStartWindowPos = window()->pos();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void TopBar::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        const QPoint delta = event->globalPosition().toPoint() - m_dragStartGlobalPos;
        window()->move(m_dragStartWindowPos + delta);
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void TopBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        m_dragging = false;
    QWidget::mouseReleaseEvent(event);
}

void TopBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        emit maximizeRestoreRequested();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
