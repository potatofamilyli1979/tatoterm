#pragma once

#include <QWidget>

class KbDocumentStore;
class TeamStore;
class SyncClient;
class SharedKbView;
class QStackedWidget;
struct KbFilter;
class KbCategoryPanel;
class KbDocListPanel;
class KbEditorView;

// 知识库主区的三列 umbrella widget——分类面板 + 文档列表 + 编辑器，横向布局，
// 跟 ConnectionManagerView 自己那三列(GroupPanel+HostListView+DetailPanel)是
// 对称的写法，避免 ConnectionManagerView 继续膨胀。
class KbView : public QWidget
{
    Q_OBJECT

public:
    // teamStore 只是原样转发给 KbEditorView(共享弹窗要用)，KbView 自己不碰。
    // syncClient 给"共享给我"那一块用——那些文档不在本地，要联网按需拉，见
    // sharedkbview.h；也用来在"保存到个人知识库"之后触发一次同步。
    explicit KbView(KbDocumentStore *store, TeamStore *teamStore, SyncClient *syncClient,
                     QWidget *parent = nullptr);

signals:
    // 讨论区里点「私信」——KbView 只是转发，真正的窗口在 ConnectionManagerView。
    void privateMessageRequested(qint64 userId, const QString &name);

public slots:
    void refresh();
    // 从命令面板直接打开一篇文档：切回"全部"分类、清掉搜索词，再选中它。
    // 不这么做的话残留的筛选/搜索会把目标文档挡在模型外，selectDocument()
    // 等于什么都没发生。
    void openDocument(const QString &id);
    // 用现成的正文新建一篇文档（命令片段导出到知识库用；跟
    // createDocumentFromHost() 的区别是正文不套代码围栏，直接按 markdown
    // 存——片段导出的是一小段结构化的笔记，不是终端原始选区）。
    void createDocumentWithContent(const QString &title, const QString &markdown);

    // 终端右键"保存到知识库"：标题预填"来源主机 时间"，选中的文字直接写进
    // 正文(多行时套一层 ``` 围栏，避免被当成 markdown 语法误渲染)，新建、
    // 保存、选中、打开、聚焦标题一次做完——文档已经写盘过一次，打开时
    // KbEditorView 是"已保存"状态，不需要用户再手动点保存。
    void createDocumentFromHost(const QString &sourceHost, const QString &content);

private:
    void handleDocumentSelected(const QString &id);
    // 删除一篇本地文档（列表右键/Delete 键、编辑器标题行的"删除"都汇到这里）。
    void handleDeleteDocument(const QString &id);
    // 在"本地文档"和"共享给我"两种形态之间切换右边两列，见实现处的注释。
    void handleFilterChanged(const KbFilter &filter);

    KbDocumentStore *m_store = nullptr;
    KbCategoryPanel *m_categoryPanel = nullptr;
    KbDocListPanel *m_docListPanel = nullptr;
    KbEditorView *m_editorView = nullptr;
    SyncClient *m_syncClient = nullptr;
    QStackedWidget *m_stack = nullptr;
    SharedKbView *m_sharedView = nullptr;
    bool m_focusTitleOnNextOpen = false;
};
