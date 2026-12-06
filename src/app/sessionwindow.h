#pragma once

#include <QJsonObject>
#include <QPoint>
#include <QRect>
#include <QVector>
#include <QTimer>
#include <QWidget>

#include "app/sessionlayout.h"

#include "core/snippet.h"
#include "core/snippetstore.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/theme.h"

class ProfileStore;
class CredentialStore;
class TrustStore;
class SyncClient;
class AssistHost;
class AssistInviteController;
class AssistInviteDialog;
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
    // 复用"逻辑)——托盘菜单、连接管理器里明确点"本地终端"都走这一个方法，
    // 这几处都是用户明确要本地终端的意思，不受"默认新建"设置影响。
    void openLocalTerminal();
    // 托盘左键用：已经有本地终端 tab 就切到最近开的那个，没有才新建。见实现处。
    void activateOrOpenLocalTerminal();

    // 临时/实验性入口——开一个用 ExperimentalLocalSession(ptyqt + libvterm，
    // 不是 QTermWidget)承载的本地终端 tab，用来在真实窗口里对比新终端组件
    // 的效果，见 docs/ARCHITECTURE.md 第 8 节、qtvt-poc/README.md。快捷键
    // Ctrl+Alt+Shift+T(main.cpp 里接的原始 QShortcut，故意不走
    // ShortcutRegistry——这是验证阶段的临时入口，不是要长期保留、允许用户
    // 改键的正式功能，等决定要不要真正替换 QTermWidget 再决定要不要把这个
    // 入口转正)。

    // 把一个已经存在、正在运行的 SessionView 接到这个窗口里，开一个新
    // tab 承载它——公开出来是给"后台保持"的会话重新找一个窗口用的
    // (main.cpp 里从后台会话列表选一个、创建/复用一个 SessionWindow，
    // 调这个方法把它接回来)，跟内部"新建连接"那条路径(connectToProfile()
    // 内部创建全新 SessionView 再调用它)共用同一个方法，不重复一遍
    // "开 tab、接信号、setActiveTab"这一整套逻辑。
    void addSession(SessionView *view, qint64 profileId = 0, qint64 sourceProfileId = 0);

    // 设置页"通用 · 启动时恢复上次会话"——main.cpp 在 aboutToQuit 时调
    // restorableSessionProfileIds() 存一份快照到 QSettings，下次启动如果
    // 开关开着就读回来调 restoreSessions()。0 代表一个不关联 profile 的本地
    // 终端(跟 SessionEntry::profileId 的"0=本地终端"语义一致)；远程桌面
    // (Rdp/Spice/Vnc)三种协议不收进快照，见头文件"仅本地终端与 SSH"的约定。
    QVector<qint64> restorableSessionProfileIds() const;
    // id==0 开一个新的本地终端；非 0 尝试 connectToProfile()，profile 已经
    // 被删或者协议不是 Local/Ssh 就跳过(不报错，静默忽略——这是"尽量恢复"
    // 不是"必须恢复"的语义)。
    void restoreSessions(const QVector<qint64> &profileIds);
    // 布局快照：tab 顺序/当前 tab/侧栏/窗口几何。崩溃安全靠"变更即存"。
    SessionLayout sessionLayout() const;
    void restoreSessionLayout(const SessionLayout &layout);
    void saveSessionLayoutNow();

    // 真正要退出整个程序前调("退出 TatoTerm"托盘菜单项，main.cpp 接线)——
    // 跟 closeEvent() 里"关窗口"那一半共用同一套"有活动会话就逐条确认/
    // 转后台保持"逻辑(见 closeEvent() 的注释)，但跳过最前面"关闭窗口时=
    // 最小化到托盘"那一步判断，因为托盘"退出"这个动作本来就是要真退出，
    // 不是"关一下窗口"，不该被那项设置拦下来退化成隐藏窗口。返回 false
    // 表示用户在确认弹窗里点了取消，调用方不应该再继续调
    // QApplication::quit()。
    bool prepareToQuit();

signals:
    // 关窗口时用户选择"保留到后台"的会话(仅 SSH/本地，见
    // CloseSessionsDialog)——这个 view 已经从窗口的子 widget 树里摘出来
    // (setParent(nullptr) + hide())，不会跟着这个窗口一起销毁，调用方
    // (main.cpp)接手它的生命周期，存进后台会话列表。
    void sessionMovedToBackground(SessionView *view, qint64 profileId);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    // 主窗口第一次显示（以及从托盘恢复且停在连接 tab）时，把焦点放到搜索框，
    // 否则要先用鼠标点一下窗口，键盘 Tab 才有焦点可切。
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    // 窗口投影画在这里(theme::paintWindowShadow)：**不能用
    // QGraphicsDropShadowEffect**，它在 Wayland/KDE 下根本不会出现在屏幕上，
    // 见那个函数的注释。
    void paintEvent(QPaintEvent *event) override;

private:
    struct SessionEntry
    {
        int tabId;
        SessionView *view;
        qint64 profileId = 0; // 0 = 不关联任何已保存的 profile(临时本地终端)
        // 这个 tab 是从哪条 profile 开出来的。跟上面的 profileId 不是一回事：
        // profileId 承担"这条连接已经有 tab 开着了吗"的复用判断，"再开一个"
        // (connectAgain)会故意把它记成 0，好让新 tab 不被后续的连接请求复用
        // 到头上。但重连需要知道原始 profile，那两种 tab 都该能重连，所以
        // 单独记一份。0 = 临时本地终端，没有可重建的来源，不显示重连入口。
        qint64 sourceProfileId = 0;
        // tab 上那个文字标记（"连接中"/"已退出"）该显示什么。存下来而不是每次
        // 重新算，是因为它现在有两个来源（会话状态 + 远程协助），需要有个地方
        // 把两者合起来决定到底显示哪一条——见 refreshTabStatusText()。
        QString stateText;
    };

    Qt::Edges edgeAt(const QPoint &pos) const;
    void closeSessionTab(int tabId);
    // closeSessionTab() 的"用户已经确认之后"那一半，不弹任何对话框。
    // 删除连接时要一次收掉多条 tab，不能每条都弹一次关闭确认。
    void removeSessionTab(int tabId);
    // 一条连接被删除后，把它名下还开着的 tab 全部收掉（含"再开一个"那种
    // profileId 记成 0、sourceProfileId 指向它的）。
    void closeSessionsForProfile(qint64 profileId);
    // 会话内那条"会话已结束"提示上的"重连"——用原始 profile 重新建一个会话，
    // 换进同一个 tab(tab 位置/顺序不变，用户不用重新找)。
    void reconnectSessionTab(int tabId);
    // 见 .cpp：新建 tab 和重连共用的一段信号接线。
    void wireSession(SessionView *view, int tabId, qint64 profileId, qint64 sourceProfileId);
    // tab 上那个发行版图标该显示哪个系统的（os-release ID，交给
    // app/tabitem.cpp 画）。本地终端用当前机器，SSH 用这条 profile 上次探测
    // 到的缓存（还没探到就返回空，等 hostFactsDetected 到了再补）。
    QString osIdForSession(SessionView *view, qint64 identityProfileId) const;
    SessionEntry *findSession(int tabId);
    SessionEntry *findSessionByProfile(qint64 profileId);
    void broadcastConnectedProfiles();

    void handleActiveTabChanged(int tabId);
    // tab 上显示哪行文字：协助中优先于连接状态（正在被别人看着/操作是更要紧的
    // 信息）。两个来源都调这一个函数，不要在各自那里直接 setTabStatusText()
    // ——两边各写一次就会互相覆盖。
    void refreshTabStatusText(int tabId);

    // ── 远程协助（docs/REMOTE_ASSIST.md）────────────────────────────────
    // 用户从会话右键菜单点了"共享给团队成员"。前置条件（登录、有团队、是不是
    // 终端、是不是已经在共享）全部在这一处判断并如实告知原因。
    void startSharingTab(int tabId);
    void handleAssistInviteReceived(const QJsonObject &session);
    // 从消息中心那条协助消息点"接受并加入"进来：拉一次待处理邀请，把最新那条
    // 交给 handleAssistInviteReceived()（跟推送到达走同一条路）。
    void openPendingAssistInvites();
    void handleAssistInviteAccepted(const QJsonObject &session);
    void handleAssistInviteDeclined(const QString &sessionId);
    // 协助方接受之后真正开始共享：建 AssistHost、挂终端、更新标记。
    void beginAssistSharing(int tabId, const QString &sessionId);
    // 共享结束（对方离开/主人停止/出错）统一收口：解绑终端、清标记、关掉
    // 还在等的那个邀请窗口。幂等。
    void endAssistSharing(const QString &reason);
    // 把"正在共享/正在被协助"写到状态栏与 tab 上。切 tab 与状态变化都调它。
    void refreshAssistMarkers();
    // 打开一个协助方视角的会话 tab（收到邀请并接受之后）。
    void openAssistViewerTab(const QString &sessionId, const QJsonObject &session);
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
    // Windows 上窗口铺满屏幕(最大化/全屏会话)时关掉投影，离开时再打开。见实现处说明。
    void syncWindowShadow();

    // ConnectionManagerView 三种"要连接"信号的处理：新连接、切到已开的
    // tab、明知已经连了还要再开一份。三者都要从 profileId 反查出完整的
    // ConnectionProfile 再决定创建哪种 SessionView，逻辑写在一起。
    void connectToProfile(qint64 profileId);
    // "+" tab 按钮/Ctrl+⇧+T 走这个方法(不是 openLocalTerminal())——读设置页
    // "通用 · 默认新建"(general/defaultNewTab)：默认本地终端就直接转发给
    // openLocalTerminal()；选"上次连接"时找 lastConnectedAt 最大的 profile
    // 连过去，没有任何连接记录(全新安装)时照样退回本地终端，不报错。
    void openDefaultNewTab();
    void switchToProfileTab(qint64 profileId);
    void connectAgain(qint64 profileId);
    SessionView *createSessionForProfile(const ConnectionProfile &profile);
    void showQuickConnect();
    // Ctrl+K 里选中"动作"类结果之后执行。放在这里而不是把 lambda 塞进
    // showQuickConnect()：动作会越来越多，集中一处方便对照快捷键表。
    void runPaletteAction(const QString &id);
    // 命令片段的全局管理窗口 / 往当前终端插入 / 导出到知识库。
    void showSnippetManager();
    void showTeamSnippets();
    void shareSnippetToTeam(const Snippet &snippet);
    bool insertIntoActiveTerminal(const QString &command);
    void exportSnippetToKnowledgeBase(const Snippet &snippet);
    // 给终端会话接上片段 store 和管理入口（wireSession() 里调）。
    void wireSnippets(SessionView *view);

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    TrustStore *m_trustStore = nullptr;
    SyncClient *m_syncClient = nullptr;
    KbDocumentStore m_kbStore; // 知识库本地存储，构造时 open()，见 .cpp
    SnippetStore m_snippetStore; // 命令片段（默认路径，构造时加载）
    TopBar *m_topBar = nullptr;
    QTimer *m_layoutSaveTimer = nullptr;
    void scheduleLayoutSave();
    QStackedWidget *m_stack = nullptr;
    // 真正可见的窗口内容包在 shell 里面的 m_card(挂 #sessionWindowCard
    // 背景 + 1px 发线边框)，四周跟 SessionWindow 之间隔着
    // theme::kWindowShadowMargin 的透明边距——阴影就画在这一圈里(见
    // SessionWindow::paintEvent())，同时它也是拖拽缩放的抓取区。
    QWidget *m_card = nullptr;
    QVBoxLayout *m_outerLayout = nullptr;
    ConnectionManagerView *m_connectionManager = nullptr;
    SessionStatusBar *m_statusBar = nullptr;
    ShortcutRouter *m_shortcuts = nullptr;
    TabPreviewPopup *m_tabPreviewPopup = nullptr;

    // ── 远程协助 ──
    // 通知口（有人请我协助 / 我发起的被接受）。登录期间常连着。
    AssistInviteController *m_assistController = nullptr;
    // 主人侧：正在共享出去的那一条会话。nullptr = 没在共享。
    AssistHost *m_assistHost = nullptr;
    // 正在等的邀请窗口（非模态——等对方接受可能要一会儿，不该把整个窗口锁住）。
    AssistInviteDialog *m_inviteDialog = nullptr;
    // 收到邀请时弹出来的那个窗口，按会话 id 索引，防止同一条邀请弹两次
    // （通知口推一次 + 消息中心手动进来一次）。
    QHash<QString, QWidget *> m_incomingDialogs;
    // 正在共享的那个 tab（-1 = 没在共享）与它对应的服务端会话 id。
    int m_sharedTabId = -1;
    QString m_assistSessionId;
    // 已经发出邀请、正在等对方接受的那个 tab（-1 = 没在等）。跟
    // m_sharedTabId 分开：接受之前还没有"正在共享"这回事。
    int m_pendingShareTabId = -1;
    // 协助方视角：正在看的那些会话（会话 id → 已开的 tabId），用来保证同一条
    // 会话只开一个 tab。
    QHash<QString, int> m_viewerTabs;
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
