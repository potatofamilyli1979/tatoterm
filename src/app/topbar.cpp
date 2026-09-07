#include "app/topbar.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPixmap>
#include <QToolButton>
#include <QWindow>

#include "app/tabbar.h"
#include "style/theme.h"

TopBar::TopBar(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_StyledBackground, true);
    // 背景/边框/按钮悬停色都交给 assets/qss/tatoterm-light.qss 的
    // #TitleBar/#WindowButton/#WindowButtonClose 规则，不再自己拼 QSS。
    setObjectName(QStringLiteral("TitleBar"));
    setFixedHeight(theme::kTopBarHeight);
    setMouseTracking(true);
    // 显式设过光标，堵住从窗口边缘缩放热区(SessionWindow::edgeAt())移进
    // 顶栏时继承双向箭头光标的问题——同一个坑 cmcc-spice-poc 的 TitleBar
    // 已经踩过一次，见那边的注释。
    setCursor(Qt::ArrowCursor);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::kSpace3(), 0, 0, 0);
    layout->setSpacing(0);

    // 设计稿里这里原来是一个纯 accent 色方块占位——正式图标资产定下来之后
    // 换成真的品牌图标(assets/icons.qrc 里 16px 那张，跟这个坑位的尺寸最
    // 接近，缩放到 14px 显示，比继续用一个纯色方块更接近最终视觉)。
    auto *logo = new QLabel(this);
    logo->setFixedSize(14, 14);
    logo->setPixmap(QPixmap(QStringLiteral(":/icons/16.png"))
                         .scaled(14, 14, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    layout->addWidget(logo);
    layout->addSpacing(theme::kSpace3());

    m_tabBar = new TabBar(this);
    layout->addWidget(m_tabBar);

    // 可拖拽空白区：这段 stretch 没有任何子 widget 占用，鼠标事件会落到
    // TopBar 自己身上，由下面的 mousePressEvent 发起 startSystemMove()。
    layout->addStretch(1);

    auto *minimizeButton = new QToolButton(this);
    minimizeButton->setText(QStringLiteral("—"));
    minimizeButton->setObjectName(QStringLiteral("WindowButton"));
    minimizeButton->setFixedSize(theme::kWindowButtonWidth, theme::kWindowButtonHeight);
    connect(minimizeButton, &QToolButton::clicked, this, &TopBar::minimizeRequested);
    layout->addWidget(minimizeButton);

    m_maximizeButton = new QToolButton(this);
    m_maximizeButton->setText(QStringLiteral("▢"));
    m_maximizeButton->setObjectName(QStringLiteral("WindowButton"));
    m_maximizeButton->setFixedSize(theme::kWindowButtonWidth, theme::kWindowButtonHeight);
    connect(m_maximizeButton, &QToolButton::clicked, this, &TopBar::maximizeRestoreRequested);
    layout->addWidget(m_maximizeButton);

    auto *closeButton = new QToolButton(this);
    closeButton->setText(QStringLiteral("✕"));
    // 单独的 objectName——设计稿把关闭按钮的 hover 换成了 accent 底色，
    // 不再是 Windows 那种红底(#e81123)，跟 #WindowButton 共用尺寸/默认态，
    // 只有 hover 态用更具体的 #WindowButtonClose:hover 选择器覆盖。
    closeButton->setObjectName(QStringLiteral("WindowButtonClose"));
    closeButton->setFixedSize(theme::kWindowButtonWidth, theme::kWindowButtonHeight);
    connect(closeButton, &QToolButton::clicked, this, &TopBar::closeRequested);
    layout->addWidget(closeButton);
    layout->addSpacing(theme::kSpace2());
}

void TopBar::setMaximizedState(bool isMaximized)
{
    m_maximizeButton->setText(isMaximized ? QStringLiteral("❐") : QStringLiteral("▢"));
    m_maximizeButton->setToolTip(isMaximized ? QStringLiteral("向下还原") : QStringLiteral("最大化"));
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
