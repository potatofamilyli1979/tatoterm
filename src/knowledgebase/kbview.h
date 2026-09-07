#pragma once

#include <QWidget>

class KbDocumentStore;
class TeamStore;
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
    explicit KbView(KbDocumentStore *store, TeamStore *teamStore, QWidget *parent = nullptr);

public slots:
    void refresh();

    // 终端右键"保存到知识库"：标题预填"来源主机 时间"，选中的文字直接写进
    // 正文(多行时套一层 ``` 围栏，避免被当成 markdown 语法误渲染)，新建、
    // 保存、选中、打开、聚焦标题一次做完——文档已经写盘过一次，打开时
    // KbEditorView 是"已保存"状态，不需要用户再手动点保存。
    void createDocumentFromHost(const QString &sourceHost, const QString &content);

private:
    void handleDocumentSelected(const QString &id);

    KbDocumentStore *m_store = nullptr;
    KbCategoryPanel *m_categoryPanel = nullptr;
    KbDocListPanel *m_docListPanel = nullptr;
    KbEditorView *m_editorView = nullptr;
    bool m_focusTitleOnNextOpen = false;
};
