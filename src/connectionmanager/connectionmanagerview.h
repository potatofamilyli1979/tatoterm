#pragma once

#include <QPointer>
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
class TeamStore;
class MessageStore;
class TeamView;
class BadgedToolButton;
class DirectMessageDialog;
class TrustStore;

// "连接"tab 的内容——图标栏(占位) + GroupPanel + HostListView + DetailPanel，
// 对应设计稿 2a/3a。这一层只负责把子组件的信号翻译成"要不要打开新连接
// 对话框""要不要发出连接请求"这些，真正创建 SessionView、判断 profile 是
// 不是已经开着 tab，都是 SessionWindow 的事——ConnectionManagerView 自己
// 不知道 tab/SessionView 的存在，只通过 connectedProfileIds 这个只读集合
// 知道"哪些 profile 当前有会话"。
//
// Phase 9(共享/团队/消息中心/升级)是"纯 UI + 交互 shell"：TeamStore/
// MessageStore 都是这个类自己 new 出来、纯内存模拟的数据，不像 KbDocumentStore
// 那样由 SessionWindow 持有再传进来——团队/消息不需要被终端右键菜单那样的
// 外部信号触及，没必要往上提一层。见 design/TatoTerm_7/ 7a 节 + 对应的 plan。
class ConnectionManagerView : public QWidget
{
    Q_OBJECT

public:
    // trustStore 只是原样转给 SettingsDialog(安全与密钥链页要用)，
    // ConnectionManagerView 自己不碰指纹数据。
    explicit ConnectionManagerView(ProfileStore *store, CredentialStore *credentials, SyncClient *syncClient,
                                   KbDocumentStore *kbStore, TrustStore *trustStore, QWidget *parent = nullptr);

    // SessionWindow 在会话增删时调用，驱动主机列表"已连接"状态和详情面板
    // 按钮文案("连接" vs "切到该 tab")。
    void setConnectedProfileIds(const QSet<qint64> &ids);

    // 主窗口显示时把焦点放到连接列表顶部的搜索框。
    void focusSearch();

    // 数据变了但不是通过这个类自己的新建/编辑对话框改的时候(比如
    // SessionWindow 在会话真正连上那一刻写了 last_connected_at)，调用方
    // 用这个方法让分组计数/主机列表/详情面板都重新读一遍数据库。
    void refreshAll();

    // 只重刷目标系统相关的显示（列表里的发行版图标 + 详情面板「系统」一节）。
    // SSH 连上之后探测结果会异步到达一次，走 refreshAll() 会把分组树和计数
    // 也白算一遍，没必要。
    void refreshHostFacts();

    // 给 SessionWindow 接终端右键菜单的知识库入口用(见 core/sessionview.h
    // 的 kbSaveNewRequested 信号)。
    void openKnowledgeBaseWithNewDocument(const QString &sourceHost, const QString &content);
    // 命令面板（Ctrl+K）的三个人口：直接打开某篇文档、打开知识库页、新建连接。
    void openKnowledgeDocument(const QString &documentId);
    void openKnowledgeBase();
    // 用现成 markdown 新建一篇知识库文档（命令片段导出用）。
    void openKnowledgeBaseWithContent(const QString &title, const QString &markdown);
    void newConnection();
    // 批量执行（工具栏 / Ctrl+K 动作）。
    void showBatchRun();
    // 部署面板（工具栏 / Ctrl+K 动作）。
    void showDeploy();
    // 会话录制列表（Ctrl+K 动作）。
    void showRecordings();

    // 团队/成员数据的真源（团队页在那里读，远程协助的"邀请谁"也从这里取）。
    // 公开出来是因为 SessionWindow 要拿它填协助邀请对话框，而团队数据实际在
    // SyncClient 手里、不属于任何一个业务页面——再开一份 TeamStore 会让同步
    // 推送分叉（两份 store 各自被 push/pull 一遍）。
    TeamStore *teamStore() const { return m_teamStore; }

    // 打开设置窗口。page 非空时直接落到那一页（AI 面板的"去设置"用）。
    void openSettingsDialog(const QString &page = QString());

protected:
    // 深浅色切换时全局 QSS 会重新加载(theme::applyStyleSheet())，那三个 SVG
    // 图标的颜色是代码填的，不会自己变，得在这里重刷一次。
    void changeEvent(QEvent *event) override;

signals:
    void newLocalTerminalRequested();
    void connectProfileRequested(qint64 profileId); // 新连接：没有已开的 tab
    void switchToTabRequested(qint64 profileId);     // 已经连接：切过去而不是再连一次
    void connectAgainRequested(qint64 profileId);    // 已经连接：仍然要求再开一个新的
    // 消息中心的协助消息上那个"接受并加入"（见 messagecenterdialog.h 的同名信号）。
    // 真正的动作在 SessionWindow 那边：它才拿得到"往哪个窗口开 tab"。
    void assistAcceptRequested();
    // 一条连接已经从数据库删掉了。SessionWindow 收到后把这条 profile 名下
    // 还开着的 tab（包括"再开一个"那种 sourceProfileId 指向它的）一并关掉
    // ——不关的话重连按钮会指向一条不存在的 profile，点了没反应。
    void profileDeleted(qint64 profileId);
    // 左侧栏「工具」菜单：片段/团队片段由 SessionWindow 打开（它才拿得到当前会话
    // 和命令片段 store）；会话录制直接在本类 showRecordings() 里打开。
    void commandSnippetsRequested();
    void teamSnippetsRequested();

private:
    void importSshConfig();
    void handleNewConnection();
    void handleEditRequested(qint64 profileId);
    void handleDeleteRequested(qint64 profileId);
    // GroupPanel 右键"删除分组"：确认之后删整棵子树，组内连接移到「未分组」。
    void handleGroupDeleteRequested(qint64 groupId, const QString &name, int profileCount, int subGroupCount);
    void handleSelectionChanged();

    // 图标栏那三个主视图图标（连接/知识库/团队）是 SVG，SVG 只当**蒙版**用、
    // 颜色在这里填：未选中跟主题的文字色(深浅色不同)，选中压在蓝底上要白色。
    // 选中态变化、深浅色切换(全局 QSS 重载)都要重刷，所以集中到这一个函数里。
    void refreshRailIcons();
    // 工具菜单里的 QAction 图标不能走 rail 的 QToolButton 着色，单独按当前主题
    // 生成 Normal/Selected 两套 pixmap（选中态是蓝底/高对比黄底，颜色不同）。
    void refreshToolsMenuIcons();

    // "连接"/"知识库"/"团队"三个 IconRail 按钮 + m_mainStack 的切换逻辑只写
    // 这一处，点击处理函数和 openKnowledgeBase*() 都调它，不用各自重复一遍
    // "切 index + 勾选按钮 + 刷新"。
    void switchToKnowledgeBaseView();
    void switchToTeamView();

    // 账号图标的文字(登录状态)和角标(待同步条数)——构造时读一次，之后
    // 跟着 SyncClient 的登录/登出/同步完成信号刷新。
    void refreshAccountIcon();
    // 消息图标的未读数角标——跟着 MessageStore::messagesChanged() 刷新。
    void refreshMessageIcon();
    // 私信未读角标——服务端 /api/messages/unread/，跟消息中心那个本地未读
    // 计数不是一回事。
    void refreshDmIcon();
    void refreshKbIcon();

    void openMessageCenter();
    void openDirectMessageDialog(qint64 userId = 0, const QString &name = QString());
    void openUpgradeDialog();

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    SyncClient *m_syncClient = nullptr;
    KbDocumentStore *m_kbStore = nullptr;
    TrustStore *m_trustStore = nullptr;
    TeamStore *m_teamStore = nullptr;
    MessageStore *m_messageStore = nullptr;
    QStackedWidget *m_mainStack = nullptr;
    QWidget *m_connectionsPage = nullptr;
    KbView *m_kbView = nullptr;
    TeamView *m_teamView = nullptr;
    QToolButton *m_connectionsButton = nullptr;
    QToolButton *m_teamButton = nullptr;
    BadgedToolButton *m_kbButton = nullptr;
    QToolButton *m_toolsButton = nullptr;
    BadgedToolButton *m_messageButton = nullptr;
    BadgedToolButton *m_dmButton = nullptr;
    QPointer<DirectMessageDialog> m_dmDialog;
    BadgedToolButton *m_upgradeButton = nullptr;
    QToolButton *m_settingsButton = nullptr;
    GroupPanel *m_groupPanel = nullptr;
    HostListView *m_hostList = nullptr;
    DetailPanel *m_detailPanel = nullptr;
    BadgedToolButton *m_accountButton = nullptr;

    QSet<qint64> m_connectedIds;
    std::optional<ConnectionProfile> m_selectedProfile;
};
