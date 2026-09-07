#pragma once

#include <QAbstractListModel>
#include <QVector>

#include "knowledgebase/kbdocument.h"

// 文档列表的底层 model——移植自 /home/david/MdNote/src/SidebarListModel，角色
// 换成 KbDocument 的字段。跟原版一样是整体 reset、不做增量 diff(见 setRows())，
// 跟本项目 HostListView::rebuildTable() 的哲学一致。
class KbDocListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role
    {
        IdRole = Qt::UserRole + 1,
        CategoryRole,
        TagsRole,
        UnsyncedRole,
        ModifiedRole,
        SummaryRole,
        ShareScopeRole, // Phase 9 共享标记——int，实际是 KbShareScope
    };

    explicit KbDocListModel(QObject *parent = nullptr);

    void setRows(const QVector<KbDocument> &rows);
    const QVector<KbDocument> &rows() const { return m_rows; }
    int indexOfId(const QString &id) const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    QVector<KbDocument> m_rows;
};
