#include "knowledgebase/kbdocitemdelegate.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFontMetrics>
#include <QPainter>

#include "knowledgebase/kbdocument.h"
#include "knowledgebase/kbdoclistmodel.h"
#include "style/theme.h"

namespace
{
// 跟 hostlistview.cpp 里的同名私有函数是同一个"相对时间"启发式，这里独立一份
// 而不是提出来共享——两处都很小，提取共享模块的收益暂时不值得为此多引入一个
// 头文件依赖。
QString relativeTime(qint64 epochMs)
{
    if (epochMs <= 0)
        return QCoreApplication::translate("KbDocItemDelegate", "从未");
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(epochMs);
    const QDate today = QDate::currentDate();
    const QDate date = dt.date();
    if (date == today)
        return dt.toString(QStringLiteral("HH:mm"));
    if (date == today.addDays(-1))
        return QCoreApplication::translate("KbDocItemDelegate", "昨天");
    if (date >= today.addDays(-6))
        return QCoreApplication::translate("KbDocItemDelegate", "%1 天前").arg(date.daysTo(today));
    if (date.year() == today.year())
        return dt.toString(QStringLiteral("M/d"));
    return dt.toString(QStringLiteral("yyyy/M/d"));
}
} // namespace

KbDocItemDelegate::KbDocItemDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

QSize KbDocItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    Q_UNUSED(option);
    Q_UNUSED(index);
    return QSize(200, 52);
}

void KbDocItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const bool selected = option.state & QStyle::State_Selected;
    const bool hovered = option.state & QStyle::State_MouseOver;
    const QRectF itemRect(option.rect);

    if (selected) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme::accent());
        painter->drawRect(itemRect);
    } else if (hovered) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme::textAlpha(4));
        painter->drawRect(itemRect);
    }

    const QColor titleColor = selected ? theme::bg() : theme::text();
    const QColor mutedColor = selected ? theme::bg() : theme::textAlpha(60);

    constexpr qreal kPadH = 10;
    constexpr qreal kPadV = 7;
    constexpr qreal kLineHeight = 16;
    const QRectF contentRect = itemRect.adjusted(kPadH, kPadV, -kPadH - 8, -kPadV);

    QFont timeFont = theme::monoFont(8);
    painter->setFont(timeFont);
    const QString timeText = relativeTime(index.data(KbDocListModel::ModifiedRole).toLongLong());
    const QFontMetricsF timeMetrics(timeFont);
    const qreal timeWidth = timeMetrics.horizontalAdvance(timeText);
    const QRectF timeRect(contentRect.right() - timeWidth, contentRect.top(), timeWidth, kLineHeight);
    painter->setPen(mutedColor);
    painter->drawText(timeRect, Qt::AlignRight | Qt::AlignVCenter, timeText);

    // Phase 9 共享标记——设计稿 7a/02"列表里的共享标记"，团队/公开共享各一个
    // 文字 tag，画在标题行、时间左边；"仅自己"(默认)不画。放在这一行而不是
    // 摘要那一行，是因为摘要行本来就要用满整行宽度，没有余量再挤一个 tag。
    const auto shareScope = static_cast<KbShareScope>(index.data(KbDocListModel::ShareScopeRole).toInt());
    qreal shareTagLeft = timeRect.left();
    if (shareScope != KbShareScope::Private) {
        const QString shareText = shareScope == KbShareScope::Team ? tr("团队") : tr("公开");
        QFont shareFont = theme::monoFont(8);
        painter->setFont(shareFont);
        const QFontMetricsF shareMetrics(shareFont);
        const qreal shareWidth = shareMetrics.horizontalAdvance(shareText) + 10;
        const QRectF shareRect(timeRect.left() - 6 - shareWidth, contentRect.top() + 2, shareWidth, kLineHeight - 4);
        painter->setPen(Qt::NoPen);
        painter->setBrush(selected ? theme::bg() : theme::accent100());
        painter->drawRect(shareRect);
        painter->setPen(selected ? theme::accent() : theme::accent700());
        painter->drawText(shareRect, Qt::AlignCenter, shareText);
        shareTagLeft = shareRect.left();
    }

    QFont titleFont = theme::headingFont(11);
    painter->setFont(titleFont);
    const QFontMetrics titleMetrics(titleFont);
    const qreal titleWidth = qMax<qreal>(0, shareTagLeft - 6 - contentRect.left());
    const QRectF titleRect(contentRect.left(), contentRect.top(), titleWidth, kLineHeight);
    const QString elidedTitle =
        titleMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, int(titleWidth));
    painter->setPen(titleColor);
    painter->drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);

    const QString summary = index.data(KbDocListModel::SummaryRole).toString();
    if (!summary.isEmpty()) {
        QFont summaryFont = theme::monoFont(8);
        painter->setFont(summaryFont);
        const QFontMetrics summaryMetrics(summaryFont);
        const QRectF summaryRect(contentRect.left(), contentRect.top() + 19, contentRect.width(), kLineHeight);
        const QString elidedSummary = summaryMetrics.elidedText(summary, Qt::ElideRight, int(summaryRect.width()));
        painter->setPen(mutedColor);
        painter->drawText(summaryRect, Qt::AlignLeft | Qt::AlignVCenter, elidedSummary);
    }

    // 右上角 5×5 待同步实心方块——设计稿明确的"未同步"视觉语言(跟图标栏角标
    // 同源)，不是数字角标，为 0/已同步时不画。这轮 unsynced() 恒为真，所以
    // 实际上每一行只要保存过就会一直显示。
    if (index.data(KbDocListModel::UnsyncedRole).toBool()) {
        const QRectF dot(itemRect.right() - 10, itemRect.top() + 6, 5, 5);
        painter->setPen(Qt::NoPen);
        painter->setBrush(selected ? theme::bg() : theme::accent());
        painter->drawRect(dot);
    }

    painter->restore();
}
