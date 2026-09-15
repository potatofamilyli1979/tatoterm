#pragma once

#include <QSortFilterProxyModel>

#include "knowledgebase/kbcategorypanel.h"

class KbDocumentStore;

// 移植自 /home/david/MdNote/src/SidebarFilterProxyModel，原版只按文件名/摘要
// 文本过滤；这里扩展成同时持有一份 KbFilter(由 KbCategoryPanel::filterChanged
// 灌入)，filterAcceptsRow() 除了文本匹配，还要查分类/标签/最近/待同步。
//
// 搜索框文案是"全文搜索"——只查标题/摘要(摘要只是正文第一个非空行)覆盖不了
// "全文"这个承诺，标题/摘要都没命中时再用 store 现读一遍正文兜底。这是按需
// 才读磁盘(标题/摘要先命中就不用读)，不是把所有文档正文都缓存进内存，知识库
// 这个规模(个人笔记，几十到几百篇)读文件的开销可以忽略。
class KbDocFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit KbDocFilterProxyModel(KbDocumentStore *store, QObject *parent = nullptr);

    void setFilterText(const QString &text);
    void setKbFilter(const KbFilter &filter);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    // 过滤条件变了之后重新过滤行，按 Qt 版本选接口，见实现处。
    void refilterRows();

    KbDocumentStore *m_store = nullptr;
    QString m_filterText;
    KbFilter m_filter;
};
