#include "app/badgedtoolbutton.h"

#include <QPainter>
#include <QPaintEvent>

#include "style/theme.h"

void BadgedToolButton::setBadgeCount(int count)
{
    m_badgeCount = count;
    if (m_badgeCount > 0)
        m_badgeDot = false;
    update();
}

void BadgedToolButton::setBadgeDot(bool on)
{
    m_badgeDot = on;
    if (m_badgeDot)
        m_badgeCount = 0;
    update();
}

void BadgedToolButton::paintEvent(QPaintEvent *event)
{
    QToolButton::paintEvent(event);

    if (m_badgeCount <= 0 && !m_badgeDot)
        return;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme::accent());

    if (m_badgeCount > 0) {
        const QRectF badgeRect(width() - 14, 0, 14, 14);
        painter.drawRect(badgeRect);
        painter.setPen(QColor(0xf2, 0xf2, 0xf3));
        painter.setFont(theme::monoFont(9));
        painter.drawText(badgeRect, Qt::AlignCenter, QString::number(qMin(m_badgeCount, 99)));
        return;
    }

    // 方块角标：7x7，右上角，比数字角标(14x14)小一圈——视觉上跟设计稿"小方块"
    // 的尺寸/位置一致(design/TatoTerm_7 7a 节"图标栏（最终）"里升级图标的角标
    // 就是这个尺寸)。
    const QRectF dotRect(width() - 11, 4, 7, 7);
    painter.drawRect(dotRect);
}
