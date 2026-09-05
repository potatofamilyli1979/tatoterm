#pragma once

#include <QSet>
#include <QWidget>
#include <optional>

#include "core/connectionprofile.h"

class ProfileStore;
class CredentialStore;
class SyncClient;
class KbDocumentStore;
class KbView;
class GroupPanel;
class HostListView;
class DetailPanel;
class QToolButton;
class QStackedWidget;

// "连接"tab 的内容——图标栏(占位) + GroupPanel + HostListView + DetailPanel，
// 对应设计稿 2a/3a。这一层只负责把子组件的信号翻译成"要不要打开新连接
// 对话框""要不要发出连接请求"这些，真正创建 SessionView、判断 profile 是
// 不是已经开着 tab，都是 SessionWindow 的事——ConnectionManagerView 自己
// 不知道 tab/SessionView 的存在，只通过 connectedProfileIds 这个只读集合
// 知道"哪些 profile 当前有会话"。
class ConnectionManagerView : public QWidget
{
    Q_OBJECT

public:
    explicit ConnectionManagerView(ProfileStore *store, CredentialStore *credentials, SyncClient *syncClient,
                                   KbDocumentStore *kbStore, QWidget *parent = nullptr);

    // SessionWindow 在会话增删时调用，驱动主机列表"已连接"状态和详情面板
    // 按钮文案("连接" vs "切到该 tab")。
    void setConnectedProfileIds(const QSet<qint64> &ids);

    // 数据变了但不是通过这个类自己的新建/编辑对话框改的时候(比如
    // SessionWindow 在会话真正连上那一刻写了 last_connected_at)，调用方
    // 用这个方法让分组计数/主机列表/详情面板都重新读一遍数据库。
    void refreshAll();

    // 给 SessionWindow 接终端右键菜单的知识库入口用(见 core/sessionview.h
    // 的 kbSaveNewRequested 信号)。
    void openKnowledgeBaseWithNewDocument(const QString &sourceHost, const QString &content);

signals:
    void newLocalTerminalRequested();
    void connectProfileRequested(qint64 profileId); // 新连接：没有已开的 tab
    void switchToTabRequested(qint64 profileId);     // 已经连接：切过去而不是再连一次
    void connectAgainRequested(qint64 profileId);    // 已经连接：仍然要求再开一个新的

private:
    void handleNewConnection();
    void handleEditRequested(qint64 profileId);
    void handleSelectionChanged();

    // "连接"/"知识库"两个 IconRail 按钮 + m_mainStack 三者的切换逻辑只写
    // 这一处，点击处理函数和 openKnowledgeBase*() 三个公开方法都调它，不用
    // 各自重复一遍"切 index + 勾选按钮 + 刷新"。
    void switchToKnowledgeBaseView();

    // 账号图标的文字(登录状态)和角标(待同步条数)——构造时读一次，之后
    // 跟着 SyncClient 的登录/登出/同步完成信号刷新。
    void refreshAccountIcon();

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    SyncClient *m_syncClient = nullptr;
    KbDocumentStore *m_kbStore = nullptr;
    QStackedWidget *m_mainStack = nullptr;
    QWidget *m_connectionsPage = nullptr;
    KbView *m_kbView = nullptr;
    QToolButton *m_kbButton = nullptr;
    GroupPanel *m_groupPanel = nullptr;
    HostListView *m_hostList = nullptr;
    DetailPanel *m_detailPanel = nullptr;
    QToolButton *m_accountButton = nullptr;

    QSet<qint64> m_connectedIds;
    std::optional<ConnectionProfile> m_selectedProfile;
};
