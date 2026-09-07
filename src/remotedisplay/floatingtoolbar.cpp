#include "remotedisplay/floatingtoolbar.h"

#include <QEnterEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QTimer>

#include "style/theme.h"

FloatingToolbar::FloatingToolbar(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_StyledBackground, true);
    // 背景/边框/高度交给 assets/qss/tatoterm-light.qss 的 #RemoteToolbar
    // 规则。工具条上的按钮走 theme::styleButton(Ghost)——那个函数现在也是
    // 设全局的 variant 属性(见 theme.cpp)，不用额外靠 "#RemoteToolbar
    // QToolButton" 这条按类型选择器命中，两边不冲突。
    setObjectName(QStringLiteral("RemoteToolbar"));
    hide();

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::kSpace2(), theme::kSpace1(), theme::kSpace2(), theme::kSpace1());
    layout->setSpacing(theme::kSpace2());

    m_statusDot = new QLabel(this);
    m_statusDot->setFixedSize(8, 8);
    theme::styleDynamic(m_statusDot, [this]() { applyStatusDotStyle(); });
    layout->addWidget(m_statusDot);

    m_titleLabel = new QLabel(this);
    // #RemoteToolbarTitle 给的是 accent 底色+反白字的徽标底色/内边距，
    // 没管字体——这里的技术性标题(协议+主机名)沿用等宽字体，跟设计稿里
    // 别处的技术标签(Kicker/地址等)是同一个约定，QSS 没写不代表不需要，
    // 显式补在本地样式里，跟 objectName 规则的 background/color 不冲突。
    m_titleLabel->setObjectName(QStringLiteral("RemoteToolbarTitle"));
    m_titleLabel->setStyleSheet(QStringLiteral("font: 500 12px 'IBM Plex Mono';"));
    layout->addWidget(m_titleLabel);

    auto addDivider = [this, layout]() {
        auto *div = new QWidget(this);
        div->setFixedSize(1, 18);
        div->setAttribute(Qt::WA_StyledBackground, true);
        theme::styleDynamic(div, [div]() {
            div->setStyleSheet(QStringLiteral("background: %1;").arg(theme::cssRgba(theme::dividerColor())));
        });
        layout->addWidget(div);
    };
    addDivider();

    auto *fullscreenButton = new QPushButton(QStringLiteral("全屏"), this);
    theme::styleButton(fullscreenButton, theme::ButtonVariant::Ghost);
    connect(fullscreenButton, &QPushButton::clicked, this, &FloatingToolbar::fullscreenToggleRequested);
    layout->addWidget(fullscreenButton);

    m_actionsLayout = new QHBoxLayout();
    m_actionsLayout->setSpacing(theme::kSpace1());
    layout->addLayout(m_actionsLayout);

    addDivider();

    auto *disconnectButton = new QPushButton(QStringLiteral("断开"), this);
    theme::styleButton(disconnectButton, theme::ButtonVariant::Secondary);
    connect(disconnectButton, &QPushButton::clicked, this, &FloatingToolbar::disconnectRequested);
    layout->addWidget(disconnectButton);

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, [this]() {
        if (!m_barHovered)
            hide();
    });

    setConnected(false);
}

void FloatingToolbar::setTitle(const QString &title)
{
    m_titleLabel->setText(title);
    adjustSize();
    reposition();
}

void FloatingToolbar::setConnected(bool connected)
{
    m_connected = connected;
    applyStatusDotStyle();
}

void FloatingToolbar::applyStatusDotStyle()
{
    m_statusDot->setStyleSheet(
        QStringLiteral("background: %1; border-radius: 4px;")
            .arg(m_connected ? theme::accent().name() : theme::cssRgba(theme::textAlpha(30))));
}

QPushButton *FloatingToolbar::addAction(const QString &text)
{
    auto *button = new QPushButton(text, this);
    theme::styleButton(button, theme::ButtonVariant::Ghost);
    m_actionsLayout->addWidget(button);
    adjustSize();
    reposition();
    return button;
}

void FloatingToolbar::attachTo(QWidget *host)
{
    m_host = host;
    setParent(host);
    host->setMouseTracking(true);
    host->installEventFilter(this);
    reposition();
    raise();
}

void FloatingToolbar::reposition()
{
    if (m_host == nullptr)
        return;
    adjustSize();
    const int x = (m_host->width() - width()) / 2;
    move(qMax(0, x), kTopMargin);
}

bool FloatingToolbar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_host) {
        if (event->type() == QEvent::Resize) {
            reposition();
        } else if (event->type() == QEvent::MouseMove) {
            auto *mouseEvent = static_cast<QMouseEvent *>(event);
            if (mouseEvent->position().y() <= kHoverZoneHeight) {
                showBar();
            } else if (!m_barHovered && isVisible()) {
                scheduleHide();
            }
        } else if (event->type() == QEvent::Leave) {
            if (!m_barHovered)
                scheduleHide();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FloatingToolbar::enterEvent(QEnterEvent *event)
{
    Q_UNUSED(event);
    m_barHovered = true;
    m_hideTimer->stop();
}

void FloatingToolbar::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    m_barHovered = false;
    scheduleHide();
}

void FloatingToolbar::showBar()
{
    m_hideTimer->stop();
    if (!isVisible()) {
        reposition();
        show();
        raise();
    }
}

void FloatingToolbar::scheduleHide()
{
    if (!m_barHovered)
        m_hideTimer->start(kHideDelayMs);
}
