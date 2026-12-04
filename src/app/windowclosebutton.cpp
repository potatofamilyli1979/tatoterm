#include "app/windowclosebutton.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>

#include "style/theme.h"

WindowCloseButton::WindowCloseButton(QWidget *parent) : QToolButton(parent)
{
    setFixedSize(theme::kWindowButtonWidth, theme::kWindowButtonHeight);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("关闭"));
    setFocusPolicy(Qt::NoFocus);
}

void WindowCloseButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const bool hot = underMouse() || isDown();
    if (hot)
        painter.fillRect(rect(), theme::accent());

    const QColor color = hot ? QColor(255, 255, 255) : theme::text();
    painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap));
    // 14×14 的 ✕ 居中；按钮固定 28×22，四周留 7px。
    const qreal left = (width() - 14.0) / 2.0;
    const qreal top = (height() - 14.0) / 2.0;
    painter.drawLine(QPointF(left, top), QPointF(left + 14.0, top + 14.0));
    painter.drawLine(QPointF(left + 14.0, top), QPointF(left, top + 14.0));
}

void WindowCloseButton::enterEvent(QEnterEvent *event)
{
    QToolButton::enterEvent(event);
    update();
}

void WindowCloseButton::leaveEvent(QEvent *event)
{
    QToolButton::leaveEvent(event);
    update();
}

void WindowCloseButton::mousePressEvent(QMouseEvent *event)
{
    QToolButton::mousePressEvent(event);
    update();
}

void WindowCloseButton::mouseReleaseEvent(QMouseEvent *event)
{
    QToolButton::mouseReleaseEvent(event);
    update();
}
