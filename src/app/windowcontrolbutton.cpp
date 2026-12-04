#include "app/windowcontrolbutton.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>

#include "style/theme.h"

WindowControlButton::WindowControlButton(Glyph glyph, QWidget *parent)
    : QToolButton(parent), m_glyph(glyph)
{
    setFixedSize(theme::kWindowButtonWidth, theme::kWindowButtonHeight);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setGlyph(glyph);
}

void WindowControlButton::setGlyph(Glyph glyph)
{
    m_glyph = glyph;
    switch (glyph) {
    case Glyph::Close:
        setToolTip(tr("关闭"));
        break;
    case Glyph::Minimize:
        setToolTip(tr("最小化"));
        break;
    case Glyph::Maximize:
        setToolTip(tr("最大化"));
        break;
    case Glyph::Restore:
        setToolTip(tr("向下还原"));
        break;
    case Glyph::Plus:
        setToolTip(tr("新建"));
        break;
    }
    update();
}

void WindowControlButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const bool hot = underMouse() || isDown();
    if (m_glyph == Glyph::Plus) {
        // tab 条上的「+」跟窗口按钮不一样：悬停用很淡的底色 + accent 线条，
        // 整块 accent 底色放在 40px 高的 tab 条上太重。
        if (hot)
            painter.fillRect(rect(), theme::textAlpha(6));
        painter.setPen(QPen(hot ? theme::accent() : theme::text(), 1.4, Qt::SolidLine, Qt::RoundCap));
    } else {
        if (hot)
            painter.fillRect(rect(), theme::accent());
        painter.setPen(QPen(hot ? QColor(255, 255, 255) : theme::text(), 1.3, Qt::SolidLine, Qt::RoundCap));
    }
    const qreal cx = width() / 2.0;
    const qreal cy = height() / 2.0;

    switch (m_glyph) {
    case Glyph::Close:
        painter.drawLine(QPointF(cx - 5, cy - 5), QPointF(cx + 5, cy + 5));
        painter.drawLine(QPointF(cx + 5, cy - 5), QPointF(cx - 5, cy + 5));
        break;
    case Glyph::Minimize:
        painter.drawLine(QPointF(cx - 5, cy + 3), QPointF(cx + 5, cy + 3));
        break;
    case Glyph::Maximize:
        painter.drawRect(QRectF(cx - 5, cy - 5, 10, 10));
        break;
    case Glyph::Restore:
        // 前窗（左下）+ 后窗的右上两条边，标准"还原"图标。
        painter.drawRect(QRectF(cx - 6, cy - 3, 8, 8));
        painter.drawLine(QPointF(cx - 2, cy - 7), QPointF(cx + 6, cy - 7));
        painter.drawLine(QPointF(cx + 6, cy - 7), QPointF(cx + 6, cy + 1));
        break;
    case Glyph::Plus:
        // 比窗口按钮的 10px 图形大一档：tab 条上的「+」旁边没有文字，
        // 10px 看起来太小，用 16px。
        painter.drawLine(QPointF(cx - 8, cy), QPointF(cx + 8, cy));
        painter.drawLine(QPointF(cx, cy - 8), QPointF(cx, cy + 8));
        break;
    }
}

void WindowControlButton::enterEvent(QEnterEvent *event)
{
    QToolButton::enterEvent(event);
    update();
}

void WindowControlButton::leaveEvent(QEvent *event)
{
    QToolButton::leaveEvent(event);
    update();
}

void WindowControlButton::mousePressEvent(QMouseEvent *event)
{
    QToolButton::mousePressEvent(event);
    update();
}

void WindowControlButton::mouseReleaseEvent(QMouseEvent *event)
{
    QToolButton::mouseReleaseEvent(event);
    update();
}
