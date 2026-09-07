#pragma once

#include <QSet>
#include <QString>
#include <QVector>
#include <QWidget>

class KbDocumentStore;
class FilterRow;
class QVBoxLayout;

// 知识库版的筛选条件——跟 connectionmanager/grouppanel.h 的 HostFilter 同一个
// 形状，字符串分类路径代替整型 group id。
struct KbFilter
{
    // SharedTeam/SharedPublic 是 Phase 9 共享功能加的——对应知识库文档的
    // shareScope 字段(见 kbdocument.h)，不是"分享给我"(那个没有真实服务端，
    // 这轮不做，见 sharedialog.cpp 的注释)，是"我自己设成团队共享/公开共享
    // 的文档"这两个筛选维度。
    enum class Kind { All, RecentEdited, Unsynced, SharedTeam, SharedPublic, Category, Tag };
    Kind kind = Kind::All;
    QSet<QString> categoryPaths; // Kind::Category 时：自己 + 所有子孙分类路径
    QString tagName;             // Kind::Tag 时用

    bool operator==(const KbFilter &other) const
    {
        return kind == other.kind && categoryPaths == other.categoryPaths && tagName == other.tagName;
    }
};

// 分类/标签面板——对应设计稿 6a/04 的第一列，algorithmically 照抄
// GroupPanel(connectionmanager/grouppanel.h)的父子聚合逻辑，数据源从 SQLite
// group 表换成 KbDocument::categoryPath 这个扁平字符串字段。objectName 直接
// 复用 "GroupPanel"/"SectionHeading"，设计稿把这两个 objectName 明确标注为
// "分组(连接)或分类(知识库)面板"共用，不需要新写 QSS。
class KbCategoryPanel : public QWidget
{
    Q_OBJECT

public:
    explicit KbCategoryPanel(KbDocumentStore *store, QWidget *parent = nullptr);

    void reload();
    void selectFilter(const KbFilter &filter);

signals:
    void filterChanged(const KbFilter &filter);
    // 搜索框文案是"全文搜索"(设计稿原文)，语义是搜文档标题/正文，不是筛选
    // 这个面板自己的分类/标签行——那是照抄 GroupPanel"筛选分组"时的误移植，
    // 已经改正，见 .cpp 里的说明。真正的过滤在 KbDocFilterProxyModel 里做，
    // 这个信号只负责把搜索框的文字转发出去。
    void searchTextChanged(const QString &text);

private:
    struct RowEntry
    {
        FilterRow *row;
        KbFilter filter;
        QString label;
    };

    void rebuildRows();

    KbDocumentStore *m_store = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    QVector<RowEntry> m_rows;
    KbFilter m_currentFilter;
    QSet<QString> m_collapsedCategories;
};
