#pragma once

#include <QPoint>
#include <QRect>
#include <QVector>
#include <QWidget>

#include "knowledgebase/kbdocumentstore.h"
#include "style/theme.h"

class ProfileStore;
class CredentialStore;
class TrustStore;
class SyncClient;
class TopBar;
class ShortcutRouter;
class ConnectionManagerView;
class SessionView;
class SessionStatusBar;
class TabPreviewPopup;
class QStackedWidget;
class QVBoxLayout;
class QCloseEvent;
struct ConnectionProfile;

// 顶层窗口——SessionWindow = 连接管理器 tab + 会话 tab，同一个窗口的两种
// 状态(见 docs/ARCHITECTURE.md 第 2 节)。无边框自绘 chrome：TopBar 顶着
// tab 条 + 窗口控制按钮，下面是 QStackedWidget 按 tab id 切换内容。
//
// 边缘拖拽缩放的实现照搬自 cmcc-spice-poc 的 MainWindow::eventFilter()
// (见 ../../cmcc-spice-poc/src/mainwindow.cpp 里那段完整的踩坑记录：0
// margins 之后子 widget 铺满整个窗口，必须在事件送到具体子 widget 之前，
// 用安装在 qApp 上的全局事件过滤器判断按下位置是否在窗口边缘)；窗口移动
// 由 TopBar 自己处理(见 app/topbar.h)。
class SessionWindow : public QWidget
{
    Q_OBJECT

public:
    explicit SessionWindow(ProfileStore *store, CredentialStore *credentials, TrustStore *trustStore,
                           SyncClient *syncClient, QWidget *parent = nullptr);

    // 新建一个本地终端 tab 并切过去(不关联任何 profile，不参与"已连接
    // 复用"逻辑)——托盘菜单、Ctrl+⇧+T 都走这一个方法。
    void openLocalTerminal();

    // 把一个已经存在、正在运行的 SessionView 接到这个窗口里，开一个新
    // tab 承载它——公开出来是给"后台保持"的会话重新找一个窗口用的
    // (main.cpp 里从后台会话列表选一个、创建/复用一个 SessionWindow，
    // 调这个方法把它接回来)，跟内部"新建连接"那条路径(connectToProfile()
    // 内部创建全新 SessionView 再调用它)共用同一个方法，不重复一遍
    // "开 tab、接信号、setActiveTab"这一整套逻辑。
    void addSession(SessionView *view, qint64 profileId = 0);

signals:
    // 关窗口时用户选择"保留到后台"的会话(仅 SSH/本地，见
    // CloseSessionsDialog)——这个 view 已经从窗口的子 widget 树里摘出来
    // (setParent(nullptr) + hide())，不会跟着这个窗口一起销毁，调用方
    // (main.cpp)接手它的生命周期，存进后台会话列表。
    void sessionMovedToBackground(SessionView *view, qint64 profileId);

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct SessionEntry
    {
        int tabId;
        SessionView *view;
        qint64 profileId = 0; // 0 = 不关联任何已保存的 profile(临时本地终端)
    };

    Qt::Edges edgeAt(const QPoint &pos) const;
    void closeSessionTab(int tabId);
    SessionEntry *findSession(int tabId);
    SessionEntry *findSessionByProfile(qint64 profileId);
    void broadcastConnectedProfiles();

    void handleActiveTabChanged(int tabId);
    // tab 悬浮预览(标题+当前画面缩略图)——TabBar::tabPreviewRequested()
    // 只给 tabId，这里反查 SessionEntry、grab() 一份当前画面丢给
    // TabPreviewPopup。见 app/tabpreviewpopup.h 顶部注释。
    void handleTabPreviewRequested(int tabId, const QPoint &globalPos);
    void handleGoToSessionIndex(int n);
    void handleGoToLastTab();
    void handleCycleTab(bool backward);
    void handleCloseCurrentTab();
    void handleFullscreenToggleRequested();
    void enterFullscreenSession();
    void exitFullscreenSession();

    // ConnectionManagerView 三种"要连接"信号的处理：新连接、切到已开的
    // tab、明知已经连了还要再开一份。三者都要从 profileId 反查出完整的
    // ConnectionProfile 再决定创建哪种 SessionView，逻辑写在一起。
    void connectToProfile(qint64 profileId);
    void switchToProfileTab(qint64 profileId);
    void connectAgain(qint64 profileId);
    SessionView *createSessionForProfile(const ConnectionProfile &profile);
    void showQuickConnect();

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    TrustStore *m_trustStore = nullptr;
    SyncClient *m_syncClient = nullptr;
    KbDocumentStore m_kbStore; // 知识库本地存储，构造时 open()，见 .cpp
    TopBar *m_topBar = nullptr;
    QStackedWidget *m_stack = nullptr;
    // 真正可见的窗口内容包在 shell(挂 QGraphicsDropShadowEffect) 里面的
    // m_card(挂 #sessionWindowCard 背景)，四周跟 SessionWindow 之间隔着
    // theme::kWindowShadowMargin 的透明边距(给阴影溢出+拖拽缩放抓取区用，
    // 见 theme.h 里那个常量的注释)。
    QWidget *m_card = nullptr;
    QVBoxLayout *m_outerLayout = nullptr;
    ConnectionManagerView *m_connectionManager = nullptr;
    SessionStatusBar *m_statusBar = nullptr;
    ShortcutRouter *m_shortcuts = nullptr;
    TabPreviewPopup *m_tabPreviewPopup = nullptr;
    QVector<SessionEntry> m_sessions;
    // handleActiveTabChanged() 用来找"切走之前是哪个 tab"——释放抓取
    // (releaseCapture())和状态栏更新都得知道旧 tab 是谁，参数里只给了新
    // tabId。初值是连接 tab 自己的 id(TabBar::kConnectionTabId)，构造
    // 函数里赋值。
    int m_activeTabId = 0;

    // 远程桌面 tab 的全屏模式——隐藏 TopBar(连带 tab 条)、锁住 tab
    // 切换快捷键，只能通过再次触发全屏切换(悬浮工具条的"全屏"按钮/F11)
    // 或者断开连接退出。见 enterFullscreenSession()/exitFullscreenSession()。
    bool m_fullscreenSessionActive = false;
    bool m_wasMaximizedBeforeFullscreen = false;

    // 抓取区就是 theme::kWindowShadowMargin 那一整圈透明边距——TopBar 现在
    // 隔着这圈边距，不会再跟窗口控制按钮抢事件，四条边可以用同一个阈值。
    static constexpr int kResizeMargin = theme::kWindowShadowMargin;

    Qt::Edges m_resizeEdges;
    QRect m_resizeStartGeometry;
    QPoint m_resizeStartGlobalPos;
};
