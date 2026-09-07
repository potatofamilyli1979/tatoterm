#include "knowledgebase/kbdoclistmodel.h"

KbDocListModel::KbDocListModel(QObject *parent) : QAbstractListModel(parent) {}

void KbDocListModel::setRows(const QVector<KbDocument> &rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

int KbDocListModel::indexOfId(const QString &id) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).id == id)
            return i;
    return -1;
}

int KbDocListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant KbDocListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const KbDocument &row = m_rows.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        return row.title.isEmpty() ? QObject::tr("未命名文档") : row.title;
    case IdRole:
        return row.id;
    case CategoryRole:
        return row.categoryPath;
    case TagsRole:
        return row.tags;
    case UnsyncedRole:
        return row.unsynced();
    case ModifiedRole:
        return row.updatedAt;
    case SummaryRole:
        return row.summary;
    case ShareScopeRole:
        return static_cast<int>(row.shareScope);
    default:
        return QVariant();
    }
}
