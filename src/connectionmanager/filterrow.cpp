#include "connectionmanager/filterrow.h"

#include <QEnterEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include "style/theme.h"

FilterRow::FilterRow(const QString &text, QWidget *parent) : QWidget(parent), m_text(text)
{
    setFixedHeight(29);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    // 分组行要能一个个用 Tab/方向键走到，而不是整块面板一个焦点。
    setFocusPolicy(Qt::StrongFocus);
}

void FilterRow::setCount(int count)
{
    m_count = count;
    update();
}

void FilterRow::setSelected(bool selected)
{
    if (m_selected == selected)
        return;
    m_selected = selected;
    update();
}

void FilterRow::setCountAccent(bool accent)
{
    m_countAccent = accent;
    update();
}

void FilterRow::setIndent(int px)
{
    m_indent = px;
    update();
}

void FilterRow::setCollapsible(bool collapsible)
{
    m_collapsible = collapsible;
    update();
}

void FilterRow::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;
    update();
}

namespace
{
constexpr int kArrowWidth = 16; // 箭头(或它的空位)固定宽度，见头文件 setCollapsible() 的注释
}

QRect FilterRow::arrowRect() const
{
    const int left = theme::kSpace3() + m_indent;
    return QRect(left, 0, kArrowWidth, height());
}

void FilterRow::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        emit clicked();
        event->accept();
        return;
    case Qt::Key_Up:
        emit moveFocus(-1);
        event->accept();
        return;
    case Qt::Key_Down:
        emit moveFocus(1);
        event->accept();
        return;
    case Qt::Key_Left:
        if (m_collapsible && !m_collapsed) {
            emit collapseToggled();
            event->accept();
            return;
        }
        break;
    case Qt::Key_Right:
        if (m_collapsible && m_collapsed) {
            emit collapseToggled();
            event->accept();
            return;
        }
        break;
    default:
        break;
    }
    QWidget::keyPressEvent(event);
}

void FilterRow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        setFocus(Qt::MouseFocusReason);
        if (m_collapsible && arrowRect().contains(event->pos()))
            emit collapseToggled();
        else
            emit clicked();
    }
    QWidget::mousePressEvent(event);
}

void FilterRow::enterEvent(QEnterEvent *event)
{
    Q_UNUSED(event);
    m_hovered = true;
    update();
}

void FilterRow::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    m_hovered = false;
    update();
}

void FilterRow::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    const QRect r = rect();

    if (m_selected)
        p.fillRect(r, theme::accent());
    else if (m_hovered)
        p.fillRect(r, theme::textAlpha(4));

    const QColor fg = m_selected ? theme::bg() : theme::text();
    const int pad = theme::kSpace3();

    // 计数和折叠箭头也走界面字体（以前是等宽），跟左栏其它文字一致；字号取
    // 控件字体小两号。
    QFont smallFont = font();
    if (smallFont.pixelSize() > 0)
        smallFont.setPixelSize(qMax(8, smallFont.pixelSize() - 2));
    else
        smallFont.setPointSizeF(qMax(6.0, smallFont.pointSizeF() - 1.0));

    int countWidth = 0;
    if (m_count >= 0) {
        const QString countText = QString::number(m_count);
        QFont countFont = smallFont;
        const QFontMetrics cfm(countFont);
        countWidth = cfm.horizontalAdvance(countText);
        p.setFont(countFont);
        p.setPen(m_selected ? theme::bg() : (m_countAccent ? theme::accent700() : theme::textAlpha(55)));
        p.drawText(QRect(r.width() - pad - countWidth, 0, countWidth, r.height()),
                   Qt::AlignVCenter | Qt::AlignRight, countText);
    }

    if (m_collapsible) {
        p.setFont(smallFont);
        p.setPen(m_selected ? theme::bg() : theme::textAlpha(50));
        p.drawText(arrowRect(), Qt::AlignVCenter | Qt::AlignLeft, m_collapsed ? QStringLiteral("▸") : QStringLiteral("▾"));
    }

    QFont labelFont = font();
    labelFont.setBold(m_selected);
    p.setFont(labelFont);
    p.setPen(fg);
    const int left = pad + m_indent + kArrowWidth;
    const int reserve = countWidth > 0 ? countWidth + theme::kSpace2() : 0;
    const int textWidth = r.width() - left - pad - reserve;
    const QFontMetrics fm(labelFont);
    const QString elided = fm.elidedText(m_text, Qt::ElideRight, textWidth);
    p.drawText(QRect(left, 0, textWidth, r.height()), Qt::AlignVCenter | Qt::AlignLeft, elided);
}
