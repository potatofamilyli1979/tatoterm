#include "knowledgebase/kbdoclistmodel.h"

#include <QDateTime>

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
    case Qt::ToolTipRole:
        // 列表里那一列时间是相对格式（当天只给时:分、今年给月/日），看不出具体到
        // 哪一秒；两篇时间接近时排序先后也就无从判断。完整时间放进悬停提示，
        // 列表本身保持简洁。updatedAt 本来就是毫秒时间戳，不存在精度不够的问题。
        return QObject::tr("修改时间：%1")
            .arg(QDateTime::fromMSecsSinceEpoch(row.updatedAt).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    case SummaryRole:
        return row.summary;
    case ShareScopeRole:
        return static_cast<int>(row.shareScope);
    default:
        return QVariant();
    }
}
