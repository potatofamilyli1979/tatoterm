#include "knowledgebase/kbdocfilterproxymodel.h"

#include <QDateTime>

#include "knowledgebase/kbdocument.h"
#include "knowledgebase/kbdoclistmodel.h"
#include "knowledgebase/kbdocumentstore.h"

KbDocFilterProxyModel::KbDocFilterProxyModel(KbDocumentStore *store, QObject *parent)
    : QSortFilterProxyModel(parent), m_store(store)
{
}

// beginFilterChange()/endFilterChange(Direction) 是 Qt 6.10 才加的接口(同时把
// invalidateRowsFilter() 标成了过时)。Debian 13 自带 Qt 6.8，没有新接口，编译直接
// 报 "beginFilterChange was not declared"，那边退回 invalidateRowsFilter()——同样只
// 重新过滤行、不动列，效果一致。
void KbDocFilterProxyModel::refilterRows()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateRowsFilter();
#endif
}

void KbDocFilterProxyModel::setFilterText(const QString &text)
{
    if (m_filterText == text)
        return;
    m_filterText = text;
    refilterRows();
}

void KbDocFilterProxyModel::setKbFilter(const KbFilter &filter)
{
    if (m_filter == filter)
        return;
    m_filter = filter;
    refilterRows();
}

bool KbDocFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    const QModelIndex index = sourceModel()->index(sourceRow, 0, sourceParent);

    if (!m_filterText.isEmpty()) {
        const QString title = index.data(Qt::DisplayRole).toString();
        const QString summary = index.data(KbDocListModel::SummaryRole).toString();
        bool matched = title.contains(m_filterText, Qt::CaseInsensitive) ||
            summary.contains(m_filterText, Qt::CaseInsensitive);
        // 标题/摘要(只是正文第一个非空行)都没命中——"全文搜索"这个承诺要求
        // 再看一眼完整正文，不能因为关键词埋在第二行以后就找不到。
        if (!matched && m_store)
            matched = m_store->loadBody(index.data(KbDocListModel::IdRole).toString()).contains(m_filterText, Qt::CaseInsensitive);
        if (!matched)
            return false;
    }

    switch (m_filter.kind) {
    case KbFilter::Kind::All:
        return true;
    case KbFilter::Kind::RecentEdited: {
        constexpr qint64 kRecentWindowMs = 7LL * 24 * 60 * 60 * 1000;
        const qint64 updatedAt = index.data(KbDocListModel::ModifiedRole).toLongLong();
        return updatedAt > 0 && QDateTime::currentMSecsSinceEpoch() - updatedAt <= kRecentWindowMs;
    }
    case KbFilter::Kind::Unsynced:
        return index.data(KbDocListModel::UnsyncedRole).toBool();
    case KbFilter::Kind::SharedTeam:
        return static_cast<KbShareScope>(index.data(KbDocListModel::ShareScopeRole).toInt()) == KbShareScope::Team;
    case KbFilter::Kind::SharedPublic:
        return static_cast<KbShareScope>(index.data(KbDocListModel::ShareScopeRole).toInt()) == KbShareScope::Public;
    case KbFilter::Kind::Category:
        return m_filter.categoryPaths.contains(index.data(KbDocListModel::CategoryRole).toString());
    case KbFilter::Kind::Tag:
        return index.data(KbDocListModel::TagsRole).toStringList().contains(m_filter.tagName);
    }
    return true;
}
