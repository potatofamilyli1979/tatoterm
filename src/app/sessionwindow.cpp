#include "app/sessionwindow.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QHash>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QMouseEvent>
#ifdef Q_OS_MACOS
#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QMenuBar>
#endif
#include <QPainter>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QSysInfo>
#include <QVBoxLayout>

#include "app/blueprintframe.h"
#include "app/closesessionsdialog.h"
#include "app/sessionstatusbar.h"
#include "app/shortcutrouter.h"
#include "app/tabbar.h"
#include "app/tabpreviewpopup.h"
#include "app/topbar.h"
#include "assist/assisthost.h"
#include "assist/assistapi.h"
#include "assist/assistincomingdialog.h"
#include "assist/assistinvitecontroller.h"
#include "assist/assistinvitedialog.h"
#include "assist/assistprotocol.h"
#include "assist/assistviewersession.h"
#include "connectionmanager/connectionmanagerview.h"
#include "app/commandpalette.h"
#include "app/sshparams.h"
#include "app/platformmenu.h"
#include "app/teamsnippetsdialog.h"
#include "app/snippetdialog.h"
#include "app/snippetprompt.h"
#include "core/connectionprofile.h"
#include "core/connectionstate.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/proxyconfig.h"
#include "core/teamsnippet.h"
#include "core/tunnelrules.h"
#include "core/sessionview.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "team/teamstore.h"
// 三个远程桌面协议可以在构建时单独关掉（cmake/Dependencies.cmake 里的
// TATOTERM_WITH_SPICE/VNC/RDP）。移植 Windows 期间各协议的依赖获取进度不
// 一样，主程序这条线不该被它们卡住；关掉之后下面的会话工厂对应分支返回
// nullptr，连接管理器那边照常显示主机、点开时报"此构建未编入该协议"。
#ifdef TATOTERM_WITH_RDP
#include "rdp/rdpsession.h"
#endif
#ifdef TATOTERM_WITH_SPICE
#include "spice/spicesession.h"
#endif
#ifdef TATOTERM_WITH_VNC
#include "vnc/vncsession.h"
#endif
#include "style/theme.h"
#include "terminal/localterminalsession.h"
#include "terminal/sshsession.h"
#include "terminal/terminalsessionbase.h"

namespace
{
// 悬停在拖拽缩放抓取区时换成对应方向的光标，是这个窗口"能拖动缩放"唯一
// 的视觉提示(无边框窗口没有系统自带的缩放光标/描边)。
Qt::CursorShape cursorForEdges(Qt::Edges edges)
{
    const bool left = edges.testFlag(Qt::LeftEdge);
    const bool right = edges.testFlag(Qt::RightEdge);
    const bool top = edges.testFlag(Qt::TopEdge);
    const bool bottom = edges.testFlag(Qt::BottomEdge);
    if ((left && top) || (right && bottom))
        return Qt::SizeFDiagCursor;
    if ((right && top) || (left && bottom))
        return Qt::SizeBDiagCursor;
    if (left || right)
        return Qt::SizeHorCursor;
    if (top || bottom)
        return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}
} // namespace

SessionWindow::SessionWindow(ProfileStore *store, CredentialStore *credentials, TrustStore *trustStore,
                             SyncClient *syncClient, QWidget *parent)
    : QWidget(parent), m_store(store), m_credentials(credentials), m_trustStore(trustStore), m_syncClient(syncClient)
{
    m_kbStore.open();
    setWindowFlag(Qt::FramelessWindowHint, true);
    // 窗口本体透明，只留 m_card 那一块不透明——GNOME/Mutter 不会给无边框
    // 窗口自动补阴影/圆角，这圈透明边距 + QGraphicsDropShadowEffect 是
    // 唯一能画出阴影的办法(见 theme::kWindowShadowMargin 的注释)。
    setAttribute(Qt::WA_TranslucentBackground, true);
    setWindowTitle(QStringLiteral("TatoTerm"));
    setWindowIcon(theme::appIcon());
    setMouseTracking(true);
    // kDefaultWindowWidth/kMinWindowWidth 等对应的是设计稿里 m_card 的可见
    // 尺寸，SessionWindow 自己比这个大一圈(两侧各加 kWindowShadowMargin)。
    resize(theme::kDefaultWindowWidth + theme::kWindowShadowMargin * 2,
           theme::kDefaultWindowHeight + theme::kWindowShadowMargin * 2);
    setMinimumSize(theme::kMinWindowWidth + theme::kWindowShadowMargin * 2,
                    theme::kMinWindowHeight + theme::kWindowShadowMargin * 2);

    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(theme::kWindowShadowMargin, theme::kWindowShadowMargin,
                                       theme::kWindowShadowMargin, theme::kWindowShadowMargin);
    m_outerLayout->setSpacing(0);

    // 阴影和背景分两层：窗口投影由 SessionWindow::paintEvent() 自己画在外圈那
    // 圈透明边距里（不能用 QGraphicsDropShadowEffect，它在 Wayland/KDE 下根本
    // 不会出现在屏幕上，见 theme::paintWindowShadow 的注释）；shell 只当"卡片
    // 子树"的容器，m_card 单独扛 QSS 背景 + 1px 发线边框，互不干扰。
    //
    // 边框(BlueprintFrame::paintEvent 里画)曾经搁置过一段时间，当时的结论
    // 是"这台机器上边框在效果子树里会画不出来"——那个结论是错的。真正的原因
    // 是边框被画在了**顶层窗口**上(不在这个子树里)：Qt 父 widget 先画、子
    // widget 后画，m_card 的不透明底把右/下两条边盖得一点不剩，而落在透明
    // 边距上的上/左两条边看着正常，于是表现成"边线只有半边"。
    // 复现与四边满格的对照在 tools/unit-tests/window_border.cpp。
    auto *shell = new QWidget(this);
    m_outerLayout->addWidget(shell);

    auto *shellLayout = new QVBoxLayout(shell);
    shellLayout->setContentsMargins(0, 0, 0, 0);
    shellLayout->setSpacing(0);

    m_card = new BlueprintFrame(shell);
    // 选择器必须精确点名这一个 widget(#objectName)，不能用裸的 "QWidget
    // { ... }"——Qt 样式表里没写选择器等价于用 "*" 通配符，作用域是
    // "这个 widget 自己 + 它所有子孙"，会把这条 background 规则套到
    // m_card 内部每一个 QWidget 子孙上(基本等于全部子控件)，导致整个
    // 应用界面看起来"哪里都是同一个颜色"——之前就是这么踩的坑。背景色
    // 规则本身挪进了 assets/qss/tatoterm-{light,dark}.qss 的
    // #sessionWindowCard(不在设计稿原有的 objectName 表里，是 TatoTerm
    // 自己无边框窗口结构特有的概念，本地追加)，不再用
    // theme::bg().name() 拼死在 C++ 里的一次性字符串——那样系统深浅色
    // 切换后 QSS 全局表会跟着重新加载，这里的写死值却永远不变，之前
    // "整个窗口一半深一半浅"的 bug 根源就是这个(GroupPanel/HostTable
    // 那两栏自己没设背景，透出来的正是这里写死的浅色)。
    m_card->setObjectName(QStringLiteral("sessionWindowCard"));
    shellLayout->addWidget(m_card);

    auto *layout = new QVBoxLayout(m_card);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_topBar = new TopBar(m_card);
    layout->addWidget(m_topBar);

    m_stack = new QStackedWidget(m_card);
    layout->addWidget(m_stack, 1);

    m_statusBar = new SessionStatusBar(m_card);
    connect(m_statusBar, &SessionStatusBar::sidePanelToggled, this, [this](bool visible) {
        if (SessionEntry *entry = findSession(m_activeTabId))
            entry->view->setSidePanelVisible(visible);
    });
    connect(m_statusBar, &SessionStatusBar::transferCancelRequested, this, [this]() {
        if (SessionEntry *entry = findSession(m_activeTabId))
            entry->view->cancelTransfer();
    });
    connect(m_statusBar, &SessionStatusBar::commandFailureAiRequested, this, [this]() {
        SessionEntry *entry = findSession(m_activeTabId);
        if (entry == nullptr)
            return;
        entry->view->askAssistant(
            tr("刚才这条命令执行失败了（退出码 %1）。请结合最近的终端输出帮我分析原因，并给出修复命令。")
                .arg(entry->view->lastCommandExitCode()));
    });
    connect(m_statusBar, &SessionStatusBar::assistantToggled, this, [this](bool visible) {
        if (SessionEntry *entry = findSession(m_activeTabId))
            entry->view->setAssistantVisible(visible);
    });
    connect(m_statusBar, &SessionStatusBar::tunnelsRequested, this, [this]() {
        if (SessionEntry *entry = findSession(m_activeTabId))
            entry->view->showTunnels();
    });
    connect(m_statusBar, &SessionStatusBar::monitorRequested, this, [this]() {
        if (SessionEntry *entry = findSession(m_activeTabId))
            entry->view->showMonitor();
    });
    connect(m_statusBar, &SessionStatusBar::recordingRequested, this, [this]() {
        if (SessionEntry *entry = findSession(m_activeTabId))
            entry->view->toggleRecording();
    });
    layout->addWidget(m_statusBar);
    m_activeTabId = TabBar::kConnectionTabId;

    m_connectionManager =
        new ConnectionManagerView(m_store, m_credentials, m_syncClient, &m_kbStore, m_trustStore, this);
    m_stack->addWidget(m_connectionManager);
    connect(m_connectionManager, &ConnectionManagerView::newLocalTerminalRequested, this,
            &SessionWindow::openLocalTerminal);
    connect(m_connectionManager, &ConnectionManagerView::commandSnippetsRequested, this,
            &SessionWindow::showSnippetManager);
    connect(m_connectionManager, &ConnectionManagerView::teamSnippetsRequested, this,
            &SessionWindow::showTeamSnippets);
    connect(m_connectionManager, &ConnectionManagerView::connectProfileRequested, this,
            &SessionWindow::connectToProfile);
    connect(m_connectionManager, &ConnectionManagerView::switchToTabRequested, this,
            &SessionWindow::switchToProfileTab);
    connect(m_connectionManager, &ConnectionManagerView::connectAgainRequested, this,
            &SessionWindow::connectAgain);
    connect(m_connectionManager, &ConnectionManagerView::profileDeleted, this,
            &SessionWindow::closeSessionsForProfile);
    // 消息中心里的协助消息 → "接受并加入"。
    connect(m_connectionManager, &ConnectionManagerView::assistAcceptRequested, this,
            &SessionWindow::openPendingAssistInvites);

    connect(m_topBar, &TopBar::minimizeRequested, this, &SessionWindow::showMinimized);
    connect(m_topBar, &TopBar::maximizeRestoreRequested, this, [this]() {
        if (isMaximized())
            showNormal();
        else
            showMaximized();
    });
    connect(m_topBar, &TopBar::closeRequested, this, &SessionWindow::close);

    connect(m_topBar->tabBar(), &TabBar::activeTabChanged, this, &SessionWindow::handleActiveTabChanged);
    connect(m_topBar->tabBar(), &TabBar::tabCloseRequested, this, &SessionWindow::closeSessionTab);

    m_tabPreviewPopup = new TabPreviewPopup(this);
    connect(m_topBar->tabBar(), &TabBar::tabPreviewRequested, this, &SessionWindow::handleTabPreviewRequested);
    connect(m_topBar->tabBar(), &TabBar::tabPreviewHideRequested, m_tabPreviewPopup, &QWidget::hide);
    // "+"按钮在还没有连接管理器实装(Phase 1)之前，没有别的目标可选，先固定
    // 开本地终端；等连接管理器能选协议了，这里要改成弹一个快速选择。
    connect(m_topBar->tabBar(), &TabBar::newTabRequested, this, &SessionWindow::openDefaultNewTab);

    m_shortcuts = new ShortcutRouter(this);
    connect(m_shortcuts, &ShortcutRouter::goToConnectionTabRequested, this, [this]() {
        if (m_fullscreenSessionActive)
            return; // 全屏时锁住 tab 切换，见 enterFullscreenSession() 的注释
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
    });
    connect(m_shortcuts, &ShortcutRouter::goToSessionTabRequested, this,
            &SessionWindow::handleGoToSessionIndex);
    connect(m_shortcuts, &ShortcutRouter::goToLastTabRequested, this, &SessionWindow::handleGoToLastTab);
    connect(m_shortcuts, &ShortcutRouter::cycleTabRequested, this, &SessionWindow::handleCycleTab);
    connect(m_shortcuts, &ShortcutRouter::newLocalTerminalRequested, this, &SessionWindow::openDefaultNewTab);
    connect(m_shortcuts, &ShortcutRouter::closeCurrentTabRequested, this,
            &SessionWindow::handleCloseCurrentTab);
    connect(m_shortcuts, &ShortcutRouter::quickConnectRequested, this, &SessionWindow::showQuickConnect);
    connect(m_shortcuts, &ShortcutRouter::toggleFilePanelRequested, this, [this]() {
        // 只对当前 tab 生效；没有侧面板的会话(本地终端/远程桌面)按了没反应，
        // 不弹提示——这是个 tab 相关的快捷键，在别的 tab 上本来就不该有行为。
        if (SessionEntry *entry = findSession(m_activeTabId)) {
            if (entry->view->hasSidePanel())
                entry->view->setSidePanelVisible(!entry->view->sidePanelVisible());
        }
    });
    connect(m_shortcuts, &ShortcutRouter::fullscreenToggleRequested, this,
            &SessionWindow::handleFullscreenToggleRequested);

    // ── 远程协助的通知口 ──
    // 只在登录状态下连（它要 JWT）。登录状态由 SyncClient 的信号驱动，不在这里
    // 主动查一次就完事——用户完全可能先启窗口再登录。
    m_assistController = new AssistInviteController(m_syncClient, this);
    connect(m_assistController, &AssistInviteController::inviteReceived, this,
            &SessionWindow::handleAssistInviteReceived);
    connect(m_assistController, &AssistInviteController::inviteAccepted, this,
            &SessionWindow::handleAssistInviteAccepted);
    connect(m_assistController, &AssistInviteController::inviteDeclined, this,
            &SessionWindow::handleAssistInviteDeclined);
    connect(m_syncClient, &SyncClient::loginFinished, this,
            [this](bool ok, const QString &) { m_assistController->setEnabled(ok); });
    connect(m_syncClient, &SyncClient::logoutFinished, this,
            [this]() { m_assistController->setEnabled(false); });
    m_assistController->setEnabled(m_syncClient->isLoggedIn());

    // 原来这里有个 Ctrl+Alt+Shift+T 打开"实验性终端"的临时快捷键。去掉了：
    // 实验性引擎(TermWidget)现在就是**唯一**的终端实现，普通的"新建本地终端"
    // 开出来的已经是它，不再需要一个并存的对照入口。

#ifdef Q_OS_MACOS
    // macOS 原生菜单栏：应用菜单 + 文件/显示/窗口。快捷键仍由 ShortcutRouter
    // 的 QShortcut 处理（Qt::CTRL 在 macOS 映射 Command），这里只放菜单动作，
    // 不重复绑 QShortcut，避免同一个键触发两次。
    auto *menuBar = new QMenuBar(this);
    menuBar->setNativeMenuBar(true);
    m_outerLayout->setMenuBar(menuBar);
    for (const platformmenu::Menu &menuDef : platformmenu::macMenus()) {
        QMenu *menu = menuBar->addMenu(menuDef.title);
        for (const platformmenu::Action &actionDef : menuDef.actions) {
            QAction *action = menu->addAction(actionDef.text);
            if (!actionDef.shortcut.isEmpty())
                action->setShortcut(actionDef.shortcut);
            if (actionDef.role == QLatin1String("about"))
                action->setMenuRole(QAction::AboutRole);
            else if (actionDef.role == QLatin1String("preferences"))
                action->setMenuRole(QAction::PreferencesRole);
            else if (actionDef.role == QLatin1String("quit"))
                action->setMenuRole(QAction::QuitRole);
            const QString id = actionDef.id;
            connect(action, &QAction::triggered, this, [this, id]() {
                if (id == QLatin1String("app.about")) {
                    QMessageBox::about(this, tr("关于 TatoTerm"),
                                       tr("TatoTerm %1\n终端与远程桌面客户端")
                                           .arg(QCoreApplication::applicationVersion()));
                } else if (id == QLatin1String("app.preferences")) {
                    m_connectionManager->openSettingsDialog();
                } else if (id == QLatin1String("app.quit")) {
                    qApp->quit();
                } else if (id == QLatin1String("file.newLocalTerminal")) {
                    openLocalTerminal();
                } else if (id == QLatin1String("file.closeTab")) {
                    if (m_activeTabId != TabBar::kConnectionTabId)
                        closeSessionTab(m_activeTabId);
                } else if (id == QLatin1String("view.commandPalette")) {
                    showQuickConnect();
                } else if (id == QLatin1String("view.fullscreen")) {
                    handleFullscreenToggleRequested();
                } else if (id == QLatin1String("window.minimize")) {
                    showMinimized();
                } else if (id == QLatin1String("window.zoom")) {
                    if (isMaximized())
                        showNormal();
                    else
                        showMaximized();
                }
            });
        }
    }
#endif

    // 边缘缩放靠全局事件过滤器拦截(见 eventFilter())，跟 cmcc-spice-poc
    // 的 MainWindow 同一个理由：0 margins 之后子 widget 铺满整个窗口，
    // SessionWindow 自己不会再直接收到边缘区域的鼠标事件。
    qApp->installEventFilter(this);
}

void SessionWindow::openLocalTerminal()
{
    addSession(new LocalTerminalSession(m_credentials, this));
}

// 托盘左键单击走这条路：**已经有本地终端就切过去，不再新建**。左键是随手点的
// 动作，原来每点一次就开一个一模一样的空终端，攒一堆没有意义(用户反馈)。
// 菜单里的"新建本地终端"仍然调 openLocalTerminal() 每次都新建——那一项的名字
// 就是"新建"，行为不该变。
//
// 选**最近开的那个**(从后往前找)：多开着几个终端时，用户心里想的通常是刚才那个。
void SessionWindow::activateOrOpenLocalTerminal()
{
    for (int i = m_sessions.size() - 1; i >= 0; --i) {
        const SessionEntry &entry = m_sessions.at(i);
        if (entry.view != nullptr && entry.view->protocol() == SessionView::Protocol::Local) {
            m_topBar->tabBar()->setActiveTab(entry.tabId);
            return;
        }
    }
    openLocalTerminal();
}

QVector<qint64> SessionWindow::restorableSessionProfileIds() const
{
    QVector<qint64> ids;
    for (const SessionEntry &entry : m_sessions) {
        const SessionView::Protocol protocol = entry.view->protocol();
        if (protocol == SessionView::Protocol::Local || protocol == SessionView::Protocol::Ssh)
            ids << entry.profileId; // 本地终端固定是 0，SSH 是真实 profileId
    }
    return ids;
}

void SessionWindow::restoreSessions(const QVector<qint64> &profileIds)
{
    for (qint64 id : profileIds) {
        if (id == 0) {
            openLocalTerminal();
            continue;
        }
        const auto profile = m_store->findProfile(id);
        // profile 可能已经被删掉，或者(理论上不该发生，防御性判断)不是
        // 快照时收进来的 Local/Ssh——两种情况都静默跳过，不是"必须恢复"。
        if (!profile.has_value() || profile->protocol != ConnectionProtocol::Ssh)
            continue;
        connectToProfile(id);
    }
}

void SessionWindow::openDefaultNewTab()
{
    const QString mode =
        QSettings().value(QStringLiteral("app/defaultNewTab"), QStringLiteral("local")).toString();
    if (mode == QStringLiteral("lastConnection")) {
        qint64 bestId = 0;
        qint64 bestAt = 0;
        for (const ConnectionProfile &p : m_store->listProfiles()) {
            if (p.lastConnectedAt > bestAt) {
                bestAt = p.lastConnectedAt;
                bestId = p.id;
            }
        }
        if (bestId != 0) {
            // "+"号的语义跟"本地终端"模式(openLocalTerminal()，从不复用、
            // 永远新建一个 tab)保持一致——用 connectAgain() 而不是
            // connectToProfile()：后者如果这条 profile 已经有 tab 开着，会
            // 直接切过去、不新建 tab；"最近使用"排序修好之后(见
            // touchLastConnected() 的注释)这条 profile 几乎总是"最近连过的
            // 那个"，也就几乎总是已经开着，导致点"+"经常表现成"切到已有
            // tab"甚至(如果那正好就是当前 tab)"看起来毫无反应"，跟设置页
            // 这一项的提示文案"Ctrl+⇧+T 建的 tab 用哪种"里"建"字的预期
            // (新建，不是复用)对不上。
            connectAgain(bestId);
            return;
        }
        // 没有任何连接记录(全新安装/从没连过)，退回本地终端，不留一个
        // 打不开新 tab 的死角。
    }
    openLocalTerminal();
}

SessionWindow::SessionEntry *SessionWindow::findSession(int tabId)
{
    for (SessionEntry &entry : m_sessions) {
        if (entry.tabId == tabId)
            return &entry;
    }
    return nullptr;
}

SessionWindow::SessionEntry *SessionWindow::findSessionByProfile(qint64 profileId)
{
    if (profileId == 0)
        return nullptr; // 0 表示"不关联 profile"，不参与复用查找
    for (SessionEntry &entry : m_sessions) {
        if (entry.profileId == profileId)
            return &entry;
    }
    return nullptr;
}

void SessionWindow::broadcastConnectedProfiles()
{
    QSet<qint64> ids;
    for (const SessionEntry &entry : m_sessions) {
        if (entry.profileId != 0)
            ids.insert(entry.profileId);
    }
    m_connectionManager->setConnectedProfileIds(ids);
}

void SessionWindow::addSession(SessionView *view, qint64 profileId, qint64 sourceProfileId)
{
    const int tabId = m_topBar->tabBar()->addSessionTab();
    m_stack->addWidget(view);
    m_sessions.append({tabId, view, profileId, sourceProfileId});

    m_topBar->tabBar()->setTabProtocolCode(tabId, SessionView::protocolCode(view->protocol()));
    m_topBar->tabBar()->setTabTitle(tabId, view->tabTitle());
    // 先拿上次缓存的探测结果把图标点亮（首次连接时还没有，等下面
    // hostFactsDetected 到了再补）。"再开一个"的 tab profileId 是 0，但
    // sourceProfileId 指回原 profile，图标和探测都按它来。
    const qint64 identityProfileId = profileId != 0 ? profileId : sourceProfileId;
    if (const QString osId = osIdForSession(view, identityProfileId); !osId.isEmpty())
        m_topBar->tabBar()->setTabOsIcon(tabId, osId);
    m_topBar->tabBar()->setTabConnected(tabId, view->state() == ConnectionState::Connected);
    // 补一次初始状态文字——SpiceSession/VncSession/RdpSession 的构造函数
    // 在 addSession() 之前就已经把状态设成 Connecting 了(默认成员初始值
    // 也是 Connecting，setState() 内部"值没变就不 emit"，这里连上
    // stateChanged 之前那次转换已经错过了)，不然新开的 tab 要等到第一次
    // 真正的状态变化(连上/失败)才会显示"连接中"。
    if (view->state() != ConnectionState::Connected)
        m_sessions.last().stateText = connectionStateLabel(view->state());
    refreshTabStatusText(tabId);

    wireSession(view, tabId, profileId, sourceProfileId);

    m_topBar->tabBar()->setActiveTab(tabId);
    broadcastConnectedProfiles();
}

QString SessionWindow::osIdForSession(SessionView *view, qint64 identityProfileId) const
{
    switch (view->protocol()) {
    case SessionView::Protocol::Local:
        // 本地终端没有远端可探测，直接用当前机器的系统标识。
        return QSysInfo::productType();
    case SessionView::Protocol::Ssh:
        if (identityProfileId != 0) {
            if (const auto facts = m_store->hostFacts(identityProfileId))
                return facts->osId;
        }
        return {};
    case SessionView::Protocol::Rdp:
    case SessionView::Protocol::Spice:
    case SessionView::Protocol::Vnc:
    case SessionView::Protocol::Assist:
        return {};
    }
    return {};
}

// addSession() 和 reconnectSessionTab() 共用的一段——重连是"换掉 view、保留
// 同一个 tabId"，新 view 的所有信号得重新接一遍，跟新建 tab 时接的完全是
// 同一套。抽出来而不是在重连那边复制一份，避免以后加信号只改了一处。
void SessionWindow::wireSession(SessionView *view, int tabId, qint64 profileId, qint64 sourceProfileId)
{
    wireSnippets(view);
    connect(view, &SessionView::titleChanged, this,
            [this, tabId](const QString &title) { m_topBar->tabBar()->setTabTitle(tabId, title); });
    auto handleStateChange = [this, tabId, profileId, view](ConnectionState state) {
        m_topBar->tabBar()->setTabConnected(tabId, state == ConnectionState::Connected);
        QString statusText;
        switch (state) {
        case ConnectionState::Connecting:
        case ConnectionState::Reconnecting:
        case ConnectionState::Failed:
            // Phase 5：三种"没连上"的状态都在 tab 上打个文字标记，不能只
            // 靠状态点的颜色区分——Failed 尤其重要，配合
            // RemoteDisplayView::showEndedBar() 显示在画面底部的具体原因，
            // 之前这两处都是空的，出错时用户完全看不出发生了什么。
            statusText = connectionStateLabel(state);
            break;
        case ConnectionState::Closed:
            // 子进程退出了，但 tab 还留着(见 TerminalSessionBase::handleFinished
            // 的注释)——tab 上打一个"已退出"标记，提醒用户这个 tab 已经没有
            // 活动会话了，画面只是冻结的最后一屏，不是还在连着。
            statusText = tr("已退出");
            break;
        case ConnectionState::Connected:
            // "最近使用"排序、状态列的相对时间都靠这一列。真正连接成功
            // (不是刚创建 tab 时的初始 Connecting)才算一次"用过"，刷新一下
            // 连接管理器让列表立刻反映新的顺序/状态。
            if (profileId != 0) {
                m_store->touchLastConnected(profileId);
                m_connectionManager->refreshAll();
            }
            break;
        }
        // tab 上那行字现在有两个来源（连接状态 + 远程协助），所以不在这里直接
        // 写 tab，而是先存进 entry 再统一刷新——两边各写一次就会互相覆盖，
        // 见 refreshTabStatusText()。
        if (SessionEntry *entry = findSession(tabId))
            entry->stateText = statusText;
        refreshTabStatusText(tabId);
        if (tabId == m_activeTabId) {
            m_statusBar->setSessionInfo(SessionView::protocolCode(view->protocol()), view->tabTitle(), state);
            // 连接中/失败/已断开：左侧 SSH 面板、隧道、录制、AI 按钮全部
            // 禁用，直到真正 Connected；否则点开会落到一个没有连接的会话上。
            m_statusBar->setSessionActionsEnabled(state == ConnectionState::Connected);
        }
    };
    // 5d0d250（远程协助）重构这个 lambda 时把这一行一起删掉了：之后所有协议的 tab
    // 状态文字和状态栏都停在创建时的"连接中"，连上/失败/断开都不再刷新。
    connect(view, &SessionView::stateChanged, this, handleStateChange);
    // 本地终端/SSH(TerminalSessionBase::configureAndStart())在构造函数里就
    // 同步把状态设成 Connected 了——发生在 createSessionForProfile() 里的
    // `new SshSession(...)`，早于这个函数把 stateChanged 接上监听，那次
    // "已连接"的转换天然错过，touchLastConnected() 永远不会为本地/SSH
    // 连接执行，last_connected_at 就一直停在 0、"最近使用"排序看起来跟
    // 没排一样(实测过：RDP/VNC/SPICE 走真实握手、状态是在 addSession() 之后
    // 异步才变 Connected，所以这几种协议反而没有这个问题)。这里连上信号
    // 之后立刻用当前状态重放一次同一套处理逻辑，把这次错过的转换补上；
    // RDP/VNC/SPICE 这时候要么还是初始的 Connecting、要么(理论上级少数情况
    // 下已经连上了)重放一次也是幂等的，不会有副作用。
    if (view->state() == ConnectionState::Connected)
        handleStateChange(view->state());

    // SSH 连上之后 SshWorker 会异步探测一次目标系统（见 ssh/sshworker.cpp 的
    // startHostFactsProbe()）。结果只落本机 SQLite 的 host_facts 表：它描述的是
    // "这台机器上次连上去时是什么样"，属于本机观测缓存，不是用户配置——跟着
    // 账号同步推到服务端没有意义，换台设备重新探测一次就有了。
    if (auto *ssh = qobject_cast<SshSession *>(view)) {
        // "再开一个"那条 tab 的 profileId 是 0，但 sourceProfileId 指回原
        // profile——探测结果照样该落到它名下，tab 图标也照样该更新。
        const qint64 factsProfileId = profileId != 0 ? profileId : sourceProfileId;
        connect(ssh, &SshSession::hostFactsDetected, this, [this, tabId, factsProfileId](const HostFacts &facts) {
            m_topBar->tabBar()->setTabOsIcon(tabId, facts.osId);
            if (factsProfileId == 0)
                return;
            if (m_store->saveHostFacts(factsProfileId, facts))
                m_connectionManager->refreshHostFacts();
        });
        // SSH 的 known_hosts 由 worker 维护；指纹变化/换密钥类型的决策写进
        // TrustStore 的审计表，设置页「打开审计日志」能看到"谁在何时接受了
        // 一个新指纹"。首次连接（Unknown）不算审计事件。
        connect(ssh, &SshSession::hostKeyDecision, this,
                [this](SshWorker::HostKeyStatus status, const QString &oldFingerprint,
                       const QString &newFingerprint, bool accepted, const QString &host, quint16 port) {
                    if (m_trustStore == nullptr)
                        return;
                    if (status == SshWorker::HostKeyStatus::Changed
                        || status == SshWorker::HostKeyStatus::Other)
                        m_trustStore->logFingerprintDecision(host, port, QStringLiteral("ssh"),
                                                             oldFingerprint, newFingerprint, accepted);
                });
    }

    // 远程桌面（RDP/VNC/SPICE）能拿到的远端标识——证书 CN / VNC desktop
    // name / 分辨率 / SPICE agent 状态，见 core/remoteidentity.h。这三种协议
    // 没有可执行通道，能拿到的只有这些；同样落本机缓存，详情面板的
    // 「远端标识」一节读它。
    {
        const qint64 identityProfileId = profileId != 0 ? profileId : sourceProfileId;
        connect(view, &SessionView::remoteIdentityChanged, this, [this, tabId, identityProfileId]() {
            if (identityProfileId == 0)
                return;
            SessionEntry *entry = findSession(tabId);
            if (entry == nullptr)
                return;
            const RemoteIdentity identity = entry->view->remoteIdentity();
            if (!identity.isValid())
                return;
            if (m_store->saveRemoteIdentity(identityProfileId, identity))
                m_connectionManager->refreshHostFacts();
        });
    }

    // 端口转发的规则数变了（开了/关了/远端有人连进来）——只在这个 tab 正是
    // 当前 tab 时更新状态栏，后台 tab 的数字等切过去时会重新查。
    connect(view, &SessionView::shellCommandFinished, this, [this, tabId](int exitCode) {
        if (tabId == m_activeTabId)
            m_statusBar->setCommandFailure(exitCode);
    });
    connect(view, &SessionView::monitorChanged, this, [this, tabId]() {
        if (tabId != m_activeTabId)
            return;
        if (SessionEntry *entry = findSession(tabId))
            m_statusBar->setMonitorText(entry->view->monitorText());
    });
    connect(view, &SessionView::tunnelsChanged, this, [this, tabId]() {
        if (tabId != m_activeTabId)
            return;
        if (SessionEntry *entry = findSession(tabId))
            m_statusBar->setTunnelButton(entry->view->supportsTunnels(), entry->view->tunnelCount());
    });
    connect(view, &SessionView::recordingChanged, this, [this, tabId](bool recording, const QString &) {
        if (tabId != m_activeTabId)
            return;
        if (SessionEntry *entry = findSession(tabId))
            m_statusBar->setRecordingButton(entry->view->supportsRecording(), recording);
    });

    connect(view, &SessionView::closeRequested, this, [this, tabId]() { closeSessionTab(tabId); });
    connect(view, &SessionView::reconnectRequested, this, [this, tabId]() { reconnectSessionTab(tabId); });
    // 只有远程桌面协议会真的发这个信号(见 core/sessionview.h 里的注释)，
    // 对本地终端/SSH 这种连接来说这条连接永远不会触发，无害。
    connect(view, &SessionView::fullscreenToggleRequested, this,
            &SessionWindow::handleFullscreenToggleRequested);
    // 键鼠抓取状态——同样只有远程桌面协议会触发，驱动状态栏左侧的
    // "已抓取 · Ctrl+Alt+Enter 释放"提示，只在这个 tab 正是当前激活的
    // tab 时才更新(后台 tab 的抓取状态变化不该影响眼前显示的内容)。
    connect(view, &SessionView::captureChanged, this, [this, tabId, view](bool captured) {
        if (tabId == m_activeTabId)
            m_statusBar->setCaptureHintVisible(captured, view->supportsCtrlAltDelete());
    });
    // 终端右键菜单的知识库入口(只有 TerminalSessionBase 会真的 emit，见
    // core/sessionview.h 的注释)——切主区到知识库视图 + 建文档逻辑在
    // ConnectionManagerView。
    connect(view, &SessionView::kbSaveNewRequested, m_connectionManager,
            &ConnectionManagerView::openKnowledgeBaseWithNewDocument);
    // 侧面板/SFTP 状态——只有 SSH 会话会真的发(见 core/sessionview.h)，
    // 且只在这个 tab 正激活时才动状态栏，后台 tab 的变化不该改眼前的显示。
    connect(view, &SessionView::sidePanelVisibilityChanged, this, [this, tabId, view](bool) {
        if (tabId != m_activeTabId)
            return;
        // 抽屉只有一个，但里面有两个页签：两个按钮的勾选状态都要按"当前
        // 是哪一页"重新问一遍，不能直接用信号带过来的 bool。
        m_statusBar->setSidePanelToggle(view->hasFilePanel(), view->sidePanelVisible());
        m_statusBar->setAssistantToggle(view->supportsAssistant(), view->assistantVisible());
    });
    connect(view, &SessionView::assistantSettingsRequested, this, [this]() {
        m_connectionManager->openSettingsDialog(QStringLiteral("AI 助手"));
    });
    connect(view, &SessionView::extraStatusChanged, this, [this, tabId](const QString &text) {
        if (tabId == m_activeTabId)
            m_statusBar->setExtraStatus(text);
    });
    connect(view, &SessionView::transferStatusChanged, this, [this, tabId, view]() {
        if (tabId == m_activeTabId)
            m_statusBar->setTransfer(view->transferText(), view->transferPercent());
    });
    // 远程协助：用户从会话右键菜单里点了"共享给团队成员"。前置条件判断都在
    // startSharingTab() 里（只有终端能共享、必须登录、同时只共享一个）。
    connect(view, &SessionView::shareRequested, this, [this, tabId]() { startSharingTab(tabId); });

}

void SessionWindow::refreshTabStatusText(int tabId)
{
    SessionEntry *entry = findSession(tabId);
    if (entry == nullptr)
        return;
    // **协助中优先于连接状态**：正被别人看着/操作，比"已连接"要紧得多，
    // 而且这正是设计 §9.3 要求的"不可被忽略的标记"。
    if (tabId == m_sharedTabId && m_assistHost != nullptr)
        m_topBar->tabBar()->setTabStatusText(tabId, tr("协助中"));
    else
        m_topBar->tabBar()->setTabStatusText(tabId, entry->stateText);
}

void SessionWindow::startSharingTab(int tabId)
{
    SessionEntry *entry = findSession(tabId);
    if (entry == nullptr)
        return;
    // 每种"不能共享"都给出具体原因。一个点不动的入口比一个能解释清楚的弹窗
    // 糟糕得多——用户只会以为程序坏了。
    if (!entry->view->canBeShared() || entry->view->shareableTerminal() == nullptr) {
        QMessageBox::information(this, tr("共享会话"),
                                 tr("目前只有本地终端与 SSH 会话可以共享。远程桌面的共享"
                                    "（转播画面）还没做。"));
        return;
    }
    if (!m_syncClient->isLoggedIn()) {
        QMessageBox::information(this, tr("共享会话"),
                                 tr("远程协助需要登录账号：对方的身份与团队关系都由服务端"
                                    "校验。请先在「账号与同步」里登录。"));
        return;
    }
    if (m_assistHost != nullptr && m_assistHost->isActive()) {
        QMessageBox::information(this, tr("共享会话"),
                                 tr("已经有一个会话正在共享中。同时只能共享一个会话，"
                                    "先停止那一个。"));
        return;
    }
    if (m_inviteDialog != nullptr) {
        // 已经开着"等对方接受"那个窗口：把它提到前面，不要开第二个（开第二个
        // 会发出第二条邀请，对方界面上就会有两个框）。
        m_inviteDialog->raise();
        m_inviteDialog->activateWindow();
        return;
    }

    auto *dialog = new AssistInviteDialog(m_connectionManager->teamStore(), m_syncClient,
                                          entry->view->tabTitle(), this);
    // 非模态：等对方接受可能要一会儿（对方可能正在开会），不该把整个窗口锁住
    // ——用户完全可能等不及了去干点别的。
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_inviteDialog = dialog;
    connect(dialog, &AssistInviteDialog::inviteSent, this, [this, tabId](const QString &sessionId,
                                                                        const QString &) {
        m_pendingShareTabId = tabId;
        m_assistSessionId = sessionId;
    });
    connect(dialog, &AssistInviteDialog::cancelled, this, [this](const QString &) {
        // 用户自己撤销了还没被接受的邀请：本地也要跟着回退，不然那个 tab 会
        // 一直停在"等待接受"的状态里。
        m_pendingShareTabId = -1;
        m_assistSessionId.clear();
    });
    connect(dialog, &QObject::destroyed, this, [this]() {
        m_inviteDialog = nullptr;
        if (m_assistHost == nullptr) {
            // 窗口关了但共享没起来（对方拒绝、或者用户撤销了）——清掉等待状态。
            if (m_pendingShareTabId >= 0) {
                m_pendingShareTabId = -1;
                m_assistSessionId.clear();
            }
            refreshAssistMarkers();
        }
    });
    dialog->show();
}

void SessionWindow::handleAssistInviteAccepted(const QJsonObject &session)
{
    const QString sessionId = AssistApi::sessionIdOf(session);
    if (sessionId.isEmpty() || m_pendingShareTabId < 0)
        return;
    SessionEntry *entry = findSession(m_pendingShareTabId);
    // 对方接受时那个 tab 可能已经被关了——那就把这条会话结束掉，不能让它挂在
    // 服务端（对方界面上会显示"正在协助"，而他其实什么也看不到）。
    if (entry == nullptr) {
        AssistApi api(m_syncClient, this);
        api.end(sessionId, QStringLiteral("owner_ended"),
                [](bool, const QJsonObject &, const QString &) {});
        m_pendingShareTabId = -1;
        m_assistSessionId.clear();
        return;
    }
    if (m_inviteDialog != nullptr)
        m_inviteDialog->markAccepted(); // 关掉"等待接受"那个窗口（accept() → deleteLater）
    beginAssistSharing(m_pendingShareTabId, sessionId);
    m_pendingShareTabId = -1;
}

void SessionWindow::beginAssistSharing(int tabId, const QString &sessionId)
{
    SessionEntry *entry = findSession(tabId);
    if (entry == nullptr)
        return;
    auto *host = new AssistHost(m_syncClient, this);
    host->setTerminal(entry->view->shareableTerminal());
    connect(host, &AssistHost::finished, this, [this](const QString &reason) { endAssistSharing(reason); });
    connect(host, &AssistHost::errorOccurred, this, [this](const QString &message) {
        // 共享期间的错误（终端字节积压、连接断了）先写到状态栏那句标记上，
        // 不弹窗打断——共享是持续动作，弹窗会一直挡着用户干活。
        m_statusBar->setAssistStatus(tr("共享出错：%1").arg(message));
    });
    connect(host, &AssistHost::peerOnlineChanged, this, [this]() { refreshAssistMarkers(); });
    connect(host, &AssistHost::controlChanged, this, [this]() { refreshAssistMarkers(); });
    connect(host, &AssistHost::scopeChanged, this, [this]() { refreshAssistMarkers(); });
    connect(host, &AssistHost::inputRejected, this, [this](const QString &) { refreshAssistMarkers(); });
    m_assistHost = host;
    m_sharedTabId = tabId;
    m_assistSessionId = sessionId;
    host->start(sessionId, QStringList{entry->view->tabTitle()});
    refreshTabStatusText(tabId);
    refreshAssistMarkers();
}

void SessionWindow::endAssistSharing(const QString &reason)
{
    if (m_assistHost == nullptr && m_sharedTabId < 0)
        return;
    if (m_assistHost != nullptr) {
        // stop() 会把主人的本地输入门控解开（见 AssistHost::finishSession()）——
        // 这一步不能省，共享期间主人可能一直敲不了字。
        m_assistHost->deleteLater();
        m_assistHost = nullptr;
    }
    const int tabId = m_sharedTabId;
    m_sharedTabId = -1;
    m_assistSessionId.clear();
    m_pendingShareTabId = -1;
    if (tabId >= 0)
        refreshTabStatusText(tabId);
    refreshAssistMarkers();
    if (!reason.isEmpty() && tabId == m_activeTabId)
        m_statusBar->setAssistStatus(tr("协助已结束：%1").arg(reason));
}

void SessionWindow::refreshAssistMarkers()
{
    // ── 状态栏 ──
    QString text;
    if (m_assistHost != nullptr && m_assistHost->isActive()) {
        const bool helperControls = m_assistHost->controlHolder() == QStringLiteral("helper");
        text = m_assistHost->peerOnline()
                   ? (helperControls ? tr("正在被协助 · 对方操作中") : tr("正在被协助 · 只读"))
                   : tr("正在被协助 · 对方未连接");
    }
    // 协助方视角：显示的是 AssistViewerSession 自己的 extraStatus()（只读/可操作/
    // 正在录制），不在这里重复一遍——同一句话写两个地方迟早不一致。
    if (m_activeTabId != m_sharedTabId)
        text.clear();
    m_statusBar->setAssistStatus(text);
}

void SessionWindow::openPendingAssistInvites()
{
    if (!m_syncClient->isLoggedIn()) {
        QMessageBox::information(this, tr("远程协助"),
                                 tr("协助邀请保存在服务端，需要先登录账号。"));
        return;
    }
    AssistApi api(m_syncClient, this);
    api.fetchIncoming([this](bool ok, const QJsonObject &payload, const QString &error) {
        if (!ok) {
            QMessageBox::warning(this, tr("远程协助"), tr("读取邀请失败：%1").arg(error));
            return;
        }
        // 那条消息里**没有会话 id**（服务端建 Message 时只写了标题/正文），所以
        // 不以消息为准，而以"服务端此刻还挂着哪些待处理邀请"为准：旧消息点进来
        // 时邀请可能早就过期或撤回了，那样弹出来的接受框是没法接受成功的。
        const QJsonArray sessions = payload.value(QStringLiteral("sessions")).toArray();
        if (sessions.isEmpty()) {
            QMessageBox::information(this, tr("远程协助"),
                                     tr("现在没有待处理的协助邀请（可能已经过期，或者对方"
                                        "已经撤回了）。"));
            return;
        }
        // 服务端按 requested_at 倒序返回。v1 同时只支持一条协助会话，所以取最新
        // 那条就行，不做选择器；但多于一条时要说一声，不能让用户以为只有一条。
        handleAssistInviteReceived(sessions.first().toObject());
        if (sessions.size() > 1) {
            QMessageBox::information(
                this, tr("远程协助"),
                tr("还有 %1 条更早的协助邀请。这个版本同时只能处理一条协助会话，"
                   "处理完这一条再看下一张。").arg(sessions.size() - 1));
        }
    });
}

void SessionWindow::handleAssistInviteReceived(const QJsonObject &session)
{
    const QString sessionId = AssistApi::sessionIdOf(session);
    if (sessionId.isEmpty())
        return;
    // 同一条邀请可能从两条路来（通知口推送 + 消息中心里手动点进来），别弹两次。
    if (m_incomingDialogs.contains(sessionId)) {
        m_incomingDialogs.value(sessionId)->raise();
        m_incomingDialogs.value(sessionId)->activateWindow();
        return;
    }
    // 已经在协助别人（或正在被别人协助）时先说清楚：v1 同时只支持一条协助会话。
    // 不拦的话两边会各连一条 WS、各自门控，行为很难解释。
    if (m_assistHost != nullptr && m_assistHost->isActive()) {
        QMessageBox::information(this, tr("有人请你协助"),
                                 tr("你正在共享自己的会话，先停止共享再来协助别人。"));
        return;
    }
    auto *dialog = new AssistIncomingDialog(m_syncClient, session, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_incomingDialogs.insert(sessionId, dialog);
    connect(dialog, &AssistIncomingDialog::accepted, this,
            [this](const QString &id, const QJsonObject &accepted) { openAssistViewerTab(id, accepted); });
    connect(dialog, &QObject::destroyed, this, [this, sessionId]() { m_incomingDialogs.remove(sessionId); });
    dialog->show();
}

void SessionWindow::openAssistViewerTab(const QString &sessionId, const QJsonObject &session)
{
    // 同一条会话只开一个 tab：接受之后的通知可能重复到达（重连、手动刷新），
    // 开两个 tab 会变成两条 WS 各自渲染同一个终端，输入也会发两遍。
    const auto existing = m_viewerTabs.constFind(sessionId);
    if (existing != m_viewerTabs.constEnd()) {
        m_topBar->tabBar()->setActiveTab(existing.value());
        return;
    }
    AssistViewerSession::Info info;
    info.sessionId = sessionId;
    const QString nickname = session.value(QStringLiteral("owner_nickname")).toString();
    const QString email = session.value(QStringLiteral("owner_email")).toString();
    info.ownerName = nickname.isEmpty() ? email : nickname;
    info.scope = session.value(QStringLiteral("granted_scope")).toString(QStringLiteral("view"));
    info.holder = session.value(QStringLiteral("control_holder")).toString(QStringLiteral("owner"));
    info.recording = session.value(QStringLiteral("recording")).toBool();
    const QJsonArray labels = session.value(QStringLiteral("target_labels")).toArray();
    for (const QJsonValue &value : labels) {
        const QString label = value.toString().trimmed();
        if (!label.isEmpty())
            info.targetLabels << label;
    }
    auto *viewer = new AssistViewerSession(m_syncClient, info, this);
    // profileId=0：这条会话不关联任何 profile，不参与"已连接复用"与"启动时恢复"
    // （见 restorableSessionProfileIds()，它只收 Local/Ssh）。
    addSession(viewer);
    m_viewerTabs.insert(sessionId, m_topBar->tabBar()->activeTab());
}

void SessionWindow::handleAssistInviteDeclined(const QString &sessionId)
{
    if (m_inviteDialog != nullptr && m_inviteDialog->sessionId() == sessionId)
        m_inviteDialog->markDeclined();
}

void SessionWindow::closeSessionTab(int tabId)
{
    SessionEntry *entry = findSession(tabId);
    if (entry == nullptr)
        return;
    // canCloseImmediately() 现在按 state() 真正判断了(见 core/sessionview.h)——
    // 连接还活着(建立中/已连接/重连中)就弹一次确认，避免手滑关掉正在用的
    // 会话；已经断开/失败的直接关，不用多此一举地问。
    if (!entry->view->canCloseImmediately()) {
        const auto reply = QMessageBox::question(
            this, tr("关闭连接"),
            tr("“%1”当前仍处于活动状态，关闭这个 tab 会断开连接。确定要关闭吗？")
                .arg(entry->view->tabTitle()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return;
    }

    removeSessionTab(tabId);
}

void SessionWindow::removeSessionTab(int tabId)
{
    scheduleLayoutSave();
    SessionEntry *entry = findSession(tabId);
    if (entry == nullptr)
        return;

    // 正在全屏显示的就是这个要被关掉的 tab——先退出全屏(恢复 TopBar、解锁
    // tab 切换)，不然 tab 摘掉之后窗口会停留在"全屏 + 找不到回去的路"这种
    // 死角(TopBar 还藏着，用户看到的是切换过去的下一个 tab 却没有任何
    // chrome 能操作)。
    if (m_fullscreenSessionActive && tabId == m_topBar->tabBar()->activeTab())
        exitFullscreenSession();

    // 关掉的正好是正在共享出去的会话 → 共享必须跟着结束：那个 TermWidget
    // 马上就要被销毁了，AssistHost 还挂着它的话，协助方那边会看到一屏冻住的
    // 画面，而主人以为"我关掉 tab 就没人看了"。反过来也一样：这是"停止共享"
    // 最自然的一个入口。
    if (tabId == m_sharedTabId)
        endAssistSharing(tr("共享的会话已关闭"));
    if (tabId == m_pendingShareTabId) {
        // 邀请还没被接受，tab 就关了：交给 handleAssistInviteAccepted() 那条
        // "tab 没了 → 结束这条会话"的路去收尾（那边会调服务端的 end）。
        // 这里只把等待状态清掉，别让标记一直挂着。
        m_pendingShareTabId = -1;
    }
    // 协助方视角：关掉的是某个正在看的会话，从索引里摘掉（否则以后同一条会话
    // 再邀请过来会被认为"已经开着"而不开新 tab，用户会以为没反应）。
    for (auto it = m_viewerTabs.begin(); it != m_viewerTabs.end();) {
        if (it.value() == tabId)
            it = m_viewerTabs.erase(it);
        else
            ++it;
    }

    // 必须在这里主动断开，不能指望 deleteLater() 之后协议客户端析构函数
    // 里那次自动触发的断开兜底——那条路径实测会崩(gdb 抓到过真实堆栈)，
    // 见 core/sessionview.h 里 disconnectSession() 的详细注释。
    entry->view->disconnectSession();

    m_topBar->tabBar()->removeSessionTab(tabId);
    m_stack->removeWidget(entry->view);
    entry->view->deleteLater();

    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions[i].tabId == tabId) {
            m_sessions.removeAt(i);
            break;
        }
    }
    broadcastConnectedProfiles();
}

void SessionWindow::closeSessionsForProfile(qint64 profileId)
{
    QVector<int> tabIds;
    for (const SessionEntry &entry : m_sessions) {
        if (entry.profileId == profileId || entry.sourceProfileId == profileId)
            tabIds.append(entry.tabId);
    }
    // 不弹关闭确认：删除连接那个对话框已经把"会话会一并关闭"说清楚了。
    for (int tabId : tabIds)
        removeSessionTab(tabId);
}

void SessionWindow::reconnectSessionTab(int tabId)
{
    SessionEntry *entry = nullptr;
    for (SessionEntry &e : m_sessions) {
        if (e.tabId == tabId) {
            entry = &e;
            break;
        }
    }
    if (!entry || entry->sourceProfileId == 0)
        return; // 临时本地终端没有可重建的来源

    const auto profile = m_store->findProfile(entry->sourceProfileId);
    if (!profile.has_value())
        return; // profile 在这期间被删了

    SessionView *replacement = createSessionForProfile(*profile);
    if (!replacement)
        return;

    // 换掉 view，但保留同一个 tabId——tab 的位置、顺序、快捷键编号都不变，
    // 用户点完"重连"之后不用重新去找自己那个 tab。不能走"关掉再新开"那条
    // 路：那样 tab 会跑到最后一个位置去。
    SessionView *old = entry->view;
    const bool wasActive = (tabId == m_activeTabId);

    old->disconnectSession(); // 见 sessionview.h 里这个方法的注释，销毁前必须先主动断
    m_stack->removeWidget(old);
    old->deleteLater();

    entry->view = replacement;
    m_stack->addWidget(replacement);
    wireSession(replacement, tabId, entry->profileId, entry->sourceProfileId);
    m_topBar->tabBar()->setTabTitle(tabId, replacement->tabTitle());
    // tab 上的状态文字要走 entry->stateText + refreshTabStatusText()(见 wireSession
    // 里的说明)，直接写 tab 会被下一次刷新覆盖。新会话此刻还在"连接中"，要显示
    // 出来——远程桌面重连要握手好几秒，什么都不显示看起来像点了没反应。
    entry->stateText = replacement->state() == ConnectionState::Connected
                           ? QString()
                           : connectionStateLabel(replacement->state());
    refreshTabStatusText(tabId);
    m_topBar->tabBar()->setTabConnected(tabId, replacement->state() == ConnectionState::Connected);
    if (wasActive) {
        // 先清抓取提示、再换页，原因见 handleActiveTabChanged()。
        m_statusBar->setCaptureHintVisible(false);
        m_statusBar->setSessionInfo(SessionView::protocolCode(replacement->protocol()), replacement->tabTitle(),
                                     replacement->state());
        m_stack->setCurrentWidget(replacement);
        replacement->setFocus();
    }
    broadcastConnectedProfiles();
}

SessionView *SessionWindow::createSessionForProfile(const ConnectionProfile &profile)
{
    switch (profile.protocol) {
    case ConnectionProtocol::Local:
        return new LocalTerminalSession(m_credentials, this);
    case ConnectionProtocol::Ssh: {
        // agent 转发是高风险能力：远端进程可以借本机 agent 的密钥签名，
        // 进而登录其他服务器。全局开关打开时，每次新建/重连交互式会话都
        // 明确提示一次，默认取消。
        if (QSettings().value(QStringLiteral("security/sshAgentForwarding"), false).toBool()
            && !qEnvironmentVariableIsEmpty("SSH_AUTH_SOCK")) {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(tr("SSH agent 转发风险"));
            box.setText(tr("SSH agent 转发已开启。"));
            box.setInformativeText(
                tr("连接成功后，远端主机上的程序可以请求本机 ssh-agent 使用你的私钥签名，"
                   "可能借此登录其他服务器。只在你信任目标主机、并且确实需要转发时继续。"));
            auto *continueButton = box.addButton(tr("仍然连接"), QMessageBox::AcceptRole);
            auto *cancelButton = box.addButton(tr("取消"), QMessageBox::RejectRole);
            box.setDefaultButton(cancelButton);
            box.exec();
            if (box.clickedButton() != continueButton)
                return nullptr;
        }
        SshConnectParams params = sshSessionParamsFromProfile(profile, m_store, m_credentials);
        return new SshSession(params, m_credentials, this);
    }
    case ConnectionProtocol::Spice: {
#ifdef TATOTERM_WITH_SPICE
        SpiceConnectParams params;
        params.host = profile.host;
        params.port = profile.port != 0 ? profile.port : 5900;
        params.credentialRef = profile.credentialRef;
        params.displayName = profile.name;
        params.proxy = proxyConfigFromOptions(profile.protocolOptions);
        if (params.proxy.isEnabled() && !params.proxy.credentialRef.isEmpty())
            params.proxyPassword = m_credentials->loadSync(params.proxy.credentialRef);
        return new SpiceSession(params, m_credentials, this);
#else
        break;
#endif
    }
    case ConnectionProtocol::Vnc: {
#ifdef TATOTERM_WITH_VNC
        VncConnectParams params;
        params.host = profile.host;
        params.port = profile.port != 0 ? profile.port : 5900;
        params.credentialRef = profile.credentialRef;
        params.displayName = profile.name;
        params.proxy = proxyConfigFromOptions(profile.protocolOptions);
        if (params.proxy.isEnabled() && !params.proxy.credentialRef.isEmpty())
            params.proxyPassword = m_credentials->loadSync(params.proxy.credentialRef);
        return new VncSession(params, m_credentials, this);
#else
        break;
#endif
    }
    case ConnectionProtocol::Rdp: {
#ifdef TATOTERM_WITH_RDP
        RdpConnectParams params;
        params.host = profile.host;
        params.port = profile.port != 0 ? profile.port : 3389;
        params.username = profile.username;
        params.credentialRef = profile.credentialRef;
        params.displayName = profile.name;
        params.proxy = proxyConfigFromOptions(profile.protocolOptions);
        if (params.proxy.isEnabled() && !params.proxy.credentialRef.isEmpty())
            params.proxyPassword = m_credentials->loadSync(params.proxy.credentialRef);
        return new RdpSession(params, m_credentials, m_trustStore, this);
#else
        break;
#endif
    }
    }
    // 走到这里只有一种情况：这个协议在本次构建里被 TATOTERM_WITH_* 关掉了
    // （上面那些 case 在编入时全都 return，不会落下来）。
    //
    // 必须在这里就把话说清楚，不能只返回 nullptr：两个调用点都是
    // `if (SessionView *view = createSessionForProfile(...))` 的写法，拿到
    // nullptr 就直接什么都不做——用户双击一台 SPICE 主机，界面毫无反应，
    // 既不像坏了也不像没编，是最难排查的那种"什么都没发生"。
    QMessageBox::warning(this, tr("无法打开会话"),
                         tr("这份构建没有编入 %1 协议的支持。")
                             .arg(connectionProtocolCode(profile.protocol)));
    return nullptr;
}

void SessionWindow::connectToProfile(qint64 profileId)
{
    if (SessionEntry *existing = findSessionByProfile(profileId)) {
        m_topBar->tabBar()->setActiveTab(existing->tabId);
        return;
    }
    const auto profile = m_store->findProfile(profileId);
    if (!profile.has_value())
        return;
    if (SessionView *view = createSessionForProfile(*profile))
        addSession(view, profileId, profileId);
}

void SessionWindow::switchToProfileTab(qint64 profileId)
{
    if (SessionEntry *existing = findSessionByProfile(profileId))
        m_topBar->tabBar()->setActiveTab(existing->tabId);
}

void SessionWindow::connectAgain(qint64 profileId)
{
    const auto profile = m_store->findProfile(profileId);
    if (!profile.has_value())
        return;
    // "再开一个"故意不走 findSessionByProfile 复用检查——用户是在已经知道
    // 这条 profile 有 tab 开着的情况下，明确要求再开一份，所以这个新 tab
    // 不登记 profileId(0)，避免它被后续别的"连接"请求误当成"已经开着"的
    // 那一个而复用到它头上。
    if (SessionView *view = createSessionForProfile(*profile))
        addSession(view, 0, profileId); // profileId 记成 0 是故意的(见上面注释)，但重连要用得着原始 profile
}

void SessionWindow::showQuickConnect()
{
    // 动作是"面板能做的事"，连接和文档从 store 里现查。顺序就是空查询时的
    // 展示顺序（动作在前，命令面板首先是个启动器）。
    QVector<PaletteAction> actions;
    actions.append({QStringLiteral("local-terminal"), tr("新建本地终端"), tr("在当前机器开一个 shell")});
    actions.append({QStringLiteral("new-connection"), tr("新建连接…"), tr("主机、协议、认证方式")});
    actions.append({QStringLiteral("knowledge-base"), tr("打开知识库"), tr("浏览、编辑、搜索文档")});
    actions.append({QStringLiteral("manage-snippets"), tr("管理命令片段…"), tr("保存、参数化、插入终端")});
    actions.append({QStringLiteral("batch-run"), tr("批量执行…"), tr("在选中的多台主机上跑同一条命令")});
    actions.append({QStringLiteral("deploy"), tr("部署…"), tr("多主机 plan / apply / rollback")});
    actions.append({QStringLiteral("recordings"), tr("会话录制…"), tr("查看、导出或删除本机会话录制")});
    actions.append({QStringLiteral("team-snippets"), tr("团队片段…"), tr("插入或复制团队共享的命令片段")});
    actions.append({QStringLiteral("settings"), tr("打开设置…"), QString()});

    CommandPaletteDialog dialog(m_store, &m_kbStore, &m_snippetStore, actions, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    switch (dialog.selectedKind()) {
    case CommandPaletteDialog::ResultKind::Connection:
        connectToProfile(dialog.selectedProfileId());
        break;
    case CommandPaletteDialog::ResultKind::KnowledgeDocument:
        // 知识库页在连接 tab 里，先切过去再定位文档。
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        m_connectionManager->openKnowledgeDocument(dialog.selectedDocumentId());
        break;
    case CommandPaletteDialog::ResultKind::Action:
        runPaletteAction(dialog.selectedActionId());
        break;
    case CommandPaletteDialog::ResultKind::Snippet: {
        const Snippet snippet = m_snippetStore.snippet(dialog.selectedSnippetId());
        QHash<QString, QString> values;
        if (snippet.id.isEmpty() || !promptSnippetValues(snippet, this, &values))
            break;
        const QString rendered = renderSnippet(snippet.command, values);
        if (!insertIntoActiveTerminal(rendered)) {
            QApplication::clipboard()->setText(rendered);
            QMessageBox::information(this, tr("命令片段"),
                                     tr("当前没有终端标签，命令已复制到剪贴板。"));
        }
        break;
    }
    case CommandPaletteDialog::ResultKind::None:
        break;
    }
}

void SessionWindow::runPaletteAction(const QString &id)
{
    if (id == QLatin1String("local-terminal")) {
        openLocalTerminal();
    } else if (id == QLatin1String("new-connection")) {
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        m_connectionManager->newConnection();
    } else if (id == QLatin1String("knowledge-base")) {
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        m_connectionManager->openKnowledgeBase();
    } else if (id == QLatin1String("manage-snippets")) {
        showSnippetManager();
    } else if (id == QLatin1String("batch-run")) {
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        m_connectionManager->showBatchRun();
    } else if (id == QLatin1String("deploy")) {
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        m_connectionManager->showDeploy();
    } else if (id == QLatin1String("recordings")) {
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        m_connectionManager->showRecordings();
    } else if (id == QLatin1String("team-snippets")) {
        showTeamSnippets();
    } else if (id == QLatin1String("settings")) {
        m_connectionManager->openSettingsDialog();
    }
}

void SessionWindow::wireSnippets(SessionView *view)
{
    auto *terminal = qobject_cast<TerminalSessionBase *>(view);
    if (terminal == nullptr)
        return;
    terminal->setSnippetStore(&m_snippetStore);
    connect(terminal, &TerminalSessionBase::manageSnippetsRequested, this, &SessionWindow::showSnippetManager);
}

void SessionWindow::showSnippetManager()
{
    SnippetDialog dialog(&m_snippetStore, this);
    dialog.setInsertHandler([this](const QString &command) { return insertIntoActiveTerminal(command); });
    dialog.setKnowledgeBaseHandler([this](const Snippet &snippet) { exportSnippetToKnowledgeBase(snippet); });
    dialog.setTeamHandlers([this]() { showTeamSnippets(); },
                           [this](const Snippet &snippet) { shareSnippetToTeam(snippet); });
    dialog.exec();
}

void SessionWindow::showTeamSnippets()
{
    TeamSnippetsDialog teamDialog(
        m_syncClient, &m_kbStore, &m_snippetStore, m_connectionManager->teamStore(),
        [this](const QString &command) { return insertIntoActiveTerminal(command); }, this);
    teamDialog.exec();
}

void SessionWindow::shareSnippetToTeam(const Snippet &snippet)
{
    if (m_syncClient == nullptr || !m_syncClient->isLoggedIn()) {
        QMessageBox::warning(this, tr("共享到团队"),
                             tr("先登录账号（设置 › 账号与同步），团队片段才能同步给其他人。"));
        return;
    }
    if (!snippet.isValid() || snippet.id.isEmpty()) {
        QMessageBox::warning(this, tr("共享到团队"), tr("先保存这个片段再共享。"));
        return;
    }
    TeamStore *teamStore = m_connectionManager->teamStore();
    const QVector<Team> teams = teamStore != nullptr ? teamStore->myTeams() : QVector<Team>();
    if (teams.isEmpty()) {
        QMessageBox::warning(this, tr("共享到团队"),
                             tr("你还没有加入任何团队，先到「团队」页加入或创建一个。"));
        return;
    }
    QString teamId = teams.first().id;
    QString teamName = teams.first().name;
    if (teams.size() > 1) {
        QStringList names;
        for (const Team &team : teams)
            names.append(team.name);
        bool ok = false;
        const QString chosen =
            QInputDialog::getItem(this, tr("共享到团队"), tr("选择团队："), names, 0, false, &ok);
        if (!ok)
            return;
        const int index = names.indexOf(chosen);
        if (index < 0)
            return;
        teamId = teams.at(index).id;
        teamName = teams.at(index).name;
    }

    if (QMessageBox::question(this, tr("共享到团队"),
                              tr("共享到「%1」后，团队成员可见且只读。\n\n"
                                 "确认命令和说明里没有密码、token、客户信息等敏感内容？")
                                  .arg(teamName),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;

    QStringList tags = snippet.tags;
    if (!tags.contains(teamsnippet::markerTag()))
        tags.append(teamsnippet::markerTag());

    QString documentId;
    for (const KbDocument &document : m_kbStore.listDocuments()) {
        if (!document.tags.contains(teamsnippet::markerTag())
            || document.shareScope != KbShareScope::Team || document.sharedTeamId != teamId)
            continue;
        Snippet existing;
        QString error;
        if (teamsnippet::parseBody(m_kbStore.loadBody(document.id), document.title, document.tags, &existing,
                                    &error)
            && existing.id == snippet.id) {
            documentId = document.id;
            break;
        }
    }
    if (documentId.isEmpty())
        documentId = m_kbStore.createDocument(snippet.name);
    if (documentId.isEmpty() || !m_kbStore.saveBody(documentId, teamsnippet::bodyFor(snippet))) {
        QMessageBox::warning(this, tr("共享失败"), tr("写入知识库文档失败。"));
        return;
    }
    KbDocument meta;
    meta.id = documentId;
    meta.title = snippet.name;
    meta.tags = tags;
    meta.shareScope = KbShareScope::Team;
    meta.sharedTeamId = teamId;
    meta.sharedEditable = false;
    if (!m_kbStore.updateMetadata(documentId, meta)) {
        QMessageBox::warning(this, tr("共享失败"), tr("保存知识库元数据失败。"));
        return;
    }
    m_syncClient->syncNow();
    QMessageBox::information(this, tr("已共享"),
                             tr("片段已共享到「%1」。团队其他成员同步知识库后可见；"
                                "共享文档只读，别人可以复制到自己的片段再修改。")
                                 .arg(teamName));
}

bool SessionWindow::insertIntoActiveTerminal(const QString &command)
{
    SessionEntry *entry = findSession(m_activeTabId);
    if (entry == nullptr || !entry->view->supportsCommandInsertion())
        return false;
    return entry->view->insertCommandText(command);
}

void SessionWindow::exportSnippetToKnowledgeBase(const Snippet &snippet)
{
    QString markdown = QStringLiteral("## %1\n\n%2\n\n```bash\n%3\n```\n")
                           .arg(snippet.name, snippet.description, snippet.command);
    if (!snippet.tags.isEmpty())
        markdown += QStringLiteral("\n标签：%1\n").arg(snippet.tags.join(QStringLiteral(" ")));
    markdown += QLatin1Char('\n');
    m_connectionManager->openKnowledgeBaseWithContent(tr("命令片段 · %1").arg(snippet.name), markdown);
}

void SessionWindow::handleActiveTabChanged(int tabId)
{
    scheduleLayoutSave();
    // 切走旧 tab 时释放它的键鼠抓取——交互规格"切 tab 切走时释放抓取"。
    // RemoteDisplayView::focusOutEvent() 本身也会在真正丢失 Qt 焦点时释放，
    // 但这里是 QStackedWidget 换页(旧 view 可能因为被隐藏而根本收不到
    // focusOutEvent)，两处都做，互不冲突。
    if (SessionEntry *previous = findSession(m_activeTabId)) {
        previous->view->releaseCapture();
        // 切走的 tab 停画面（设置项开着的话）。连接不断，只是不再重绘。
        if (QSettings().value(QStringLiteral("remoteDesktop/pauseWhenHidden"), true).toBool())
            previous->view->setRenderingPaused(true);
    }
    m_activeTabId = tabId;

    if (tabId == TabBar::kConnectionTabId) {
        m_stack->setCurrentWidget(m_connectionManager);
        m_statusBar->clear();
        return;
    }    if (SessionEntry *entry = findSession(tabId)) {
        // 先清掉上一个 tab 遗留的抓取提示，**再换页、再 setFocus()**。换页本身就可能
        // 把焦点交给新 view：焦点原本在 m_stack 里被隐藏的那一页时，
        // QStackedWidget::setCurrentWidget() 会把焦点移到新页(经 focus proxy 落到
        // RemoteDisplayView)，同步触发 focusInEvent() -> captureChanged(true)。清提示
        // 要是排在换页之后，就会把这次更新抹掉；随后的 setFocus() 因为已经有焦点
        // 不会再来 focusIn，m_captured 也已经是 true 不会再 emit——提示就再也出不来，
        // 点画面也没用，只有 Ctrl+Alt+Enter 显式切换才能让它重新显示(实测日志：
        // setCaptureHintVisible(true) 之后 2ms 紧跟一次 false)。
        m_statusBar->setCaptureHintVisible(false);
        entry->view->setRenderingPaused(false);
        m_stack->setCurrentWidget(entry->view);
        m_statusBar->setSessionInfo(SessionView::protocolCode(entry->view->protocol()), entry->view->tabTitle(),
                                     entry->view->state());
        m_statusBar->setSessionActionsEnabled(entry->view->state() == ConnectionState::Connected);
        m_statusBar->setSidePanelToggle(entry->view->hasFilePanel(), entry->view->sidePanelVisible());
        m_statusBar->setAssistantToggle(entry->view->supportsAssistant(), entry->view->assistantVisible());
        m_statusBar->setTunnelButton(entry->view->supportsTunnels(), entry->view->tunnelCount());
        m_statusBar->setRecordingButton(entry->view->supportsRecording(), entry->view->isRecording());
        m_statusBar->setMonitorText(entry->view->monitorText());
        m_statusBar->setCommandFailure(entry->view->lastCommandExitCode());
        m_statusBar->setExtraStatus(entry->view->extraStatus());
        m_statusBar->setTransfer(entry->view->transferText(), entry->view->transferPercent());
        // 切过去之后要能直接打字，不然每次切 tab 都得先点一下终端才能输入。
        // TerminalSessionBase 构造函数里把 QTermWidget 设成了
        // setFocusProxy()，所以给 SessionView 本身 setFocus() 就够了，会自动
        // 转发到真正的 QTermWidget。这个方法覆盖了新开 tab/点 tab/快捷键
        // 切换/"切到该 tab"复用这几条路径，因为它们最终都会走到
        // TabBar::activeTabChanged 这一个信号。
        entry->view->setFocus();
    }
    // 协助标记只在共享的那个 tab 上显示（见 refreshAssistMarkers()）：切到别的
    // tab 就该收起来——那句"正在被协助"说的是这个会话，不是整个窗口。
    refreshAssistMarkers();
}

void SessionWindow::handleTabPreviewRequested(int tabId, const QPoint &globalPos)
{
    SessionEntry *entry = findSession(tabId);
    if (entry == nullptr)
        return;
    // entry->view 即使当前不是 QStackedWidget 的 currentWidget()，尺寸也是
    // 跟着 stack 走的(QStackedLayout 给所有 page 都摆好了 geometry，只是
    // 非当前页 hide() 掉)，grab() 走 render() 强制重绘，不依赖"当前是否
    // 真的显示在屏幕上"，能拿到该 tab 最新一帧画面。
    const QPixmap thumbnail = entry->view->grab();
    m_tabPreviewPopup->showFor(entry->view->tabTitle(), thumbnail, globalPos);
}

void SessionWindow::handleGoToSessionIndex(int n)
{
    if (m_fullscreenSessionActive)
        return; // 全屏时锁住 tab 切换，见 enterFullscreenSession() 的注释
    const int index = n - 1;
    if (index < 0 || index >= m_sessions.size())
        return;
    m_topBar->tabBar()->setActiveTab(m_sessions[index].tabId);
}

void SessionWindow::handleGoToLastTab()
{
    if (m_fullscreenSessionActive)
        return;
    if (m_sessions.isEmpty()) {
        m_topBar->tabBar()->setActiveTab(TabBar::kConnectionTabId);
        return;
    }
    m_topBar->tabBar()->setActiveTab(m_sessions.last().tabId);
}

void SessionWindow::handleCycleTab(bool backward)
{
    if (m_fullscreenSessionActive)
        return;
    // 按"最近使用"顺序循环，不是按 tab 条上的左右位置——交互规格明确写的
    // 是"按最近使用顺序循环 tab"。把连接 tab 也并进这个环里，Ctrl+Tab 能
    // 循环到它。
    QList<int> order = m_topBar->tabBar()->mruOrder();
    if (!order.contains(TabBar::kConnectionTabId))
        order.append(TabBar::kConnectionTabId);
    if (order.size() < 2)
        return;

    const int current = m_topBar->tabBar()->activeTab();
    const int idx = order.indexOf(current);
    if (idx < 0)
        return;
    const int nextIdx = backward ? (idx - 1 + order.size()) % order.size() : (idx + 1) % order.size();
    m_topBar->tabBar()->setActiveTab(order.at(nextIdx));
}

void SessionWindow::handleCloseCurrentTab()
{
    const int active = m_topBar->tabBar()->activeTab();
    if (active == TabBar::kConnectionTabId)
        return; // 连接 tab 固定不可关闭
    closeSessionTab(active);
}

// 窗口铺满屏幕(最大化 / 全屏会话)时阴影无处可画——边距会变成 0(见
// changeEvent())，这里只需要重画一帧。
//
// 历史：以前阴影是挂在 shell 上的 QGraphicsDropShadowEffect，Windows 上窗口铺满时
// 它的重绘范围会往 shell 外各扩一个模糊半径，脏区域整个越出窗口，
// UpdateLayeredWindowIndirect 直接失败(整帧被丢、屏幕上留着铺满之前的旧画面，
// 之后只有不越界的小块重绘能提交成功，新旧拼在一起)，当时靠在这个函数里把 effect
// 关掉绕过。阴影改成自绘之后(theme::paintWindowShadow)，绘制范围永远在窗口矩形
// 内，那个坑从根上没有了。
void SessionWindow::syncWindowShadow()
{
    update();
}

void SessionWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    // 阴影画在那圈透明边距里；最大化边距为 0 时这个函数直接返回。
    const QMargins margins = m_outerLayout->contentsMargins();
    theme::paintWindowShadow(painter, rect().adjusted(margins.left(), margins.top(), -margins.right(),
                                                     -margins.bottom()),
                             margins.left());
}

void SessionWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::WindowStateChange) {
        m_topBar->setMaximizedState(isMaximized());
        // 最大化贴着整个可用区域，跟屏幕边缘之间没有空隙可以画阴影，留着
        // 那圈透明边距只会让窗口内容看起来比"最大化"该有的范围小一圈；
        // 全屏会话状态自己管这个边距(见 enter/exitFullscreenSession())，
        // 这里不要跟它打架。
        if (!m_fullscreenSessionActive) {
            const int margin = isMaximized() ? 0 : theme::kWindowShadowMargin;
            m_outerLayout->setContentsMargins(margin, margin, margin, margin);
        }
        syncWindowShadow();
        // 最大化之后 eventFilter() 直接早退，不会再更新光标——如果之前正
        // 好悬停在边缘留下了缩放光标，这里得手动收掉，不然会一直卡着。
        if (isMaximized())
            setCursor(Qt::ArrowCursor);
    }
    QWidget::changeEvent(event);
}

void SessionWindow::closeEvent(QCloseEvent *event)
{
    // 设置页"通用 · 关闭窗口时"(SettingsGeneralPage)——选"最小化到托盘"时，
    // 点 ✕ 等价于隐藏窗口，会话原样保留在这个窗口里继续跑，不走下面的
    // "逐条确认"流程(那套是给真的要断开会话用的，最小化不断开任何东西)。
    // main.cpp 的 ensureWindow() 用 QPointer 判断"窗口还在不在"，隐藏而不是
    // 销毁正好让托盘点击/双击能直接把这同一个窗口找回来，不需要额外接线。
    // 这里的兜底默认值必须跟 settingsgeneralpage.cpp 里那个 Segmented 控件
    // 的兜底默认值(minimize)保持一致——两边曾经各写各的("quit" vs
    // "minimize")，用户从没手动碰过这项设置时，设置页看起来选中的是"最小化
    // 到托盘"，但 ✕ 按钮实际走的是"退出程序"分支，会把 SessionWindow(连带
    // ConnectionManagerView 持有的 TeamStore/MessageStore，见
    // SyncClient::attachTeamStore() 的注释)整个销毁掉，托盘重新打开的是一个
    // 全新窗口——这正是"关主窗口再从托盘打开，团队/消息看起来没了"这类问题
    // 的诱因之一。"最小化到托盘"也更符合 main.cpp 里"托盘常驻"这个设计初衷，
    // 选它做默认值而不是反过来改设置页。
    const QString closeAction =
        QSettings().value(QStringLiteral("app/closeWindowAction"), QStringLiteral("minimize")).toString();
    if (closeAction == QStringLiteral("minimize")) {
        event->ignore();
        hide();
        return;
    }

    if (!prepareToQuit()) {
        event->ignore();
        return;
    }
    // 留在 m_sessions 里的(本来就不活跃的，或者刚断开过的)跟着
    // WA_DeleteOnClose 正常销毁，不需要在这里额外处理。
    event->accept();
}

bool SessionWindow::prepareToQuit()
{
    // 交互规格"关窗口"一条：有活动会话时逐条勾选确认，被勾掉(取消勾选)
    // 的 SSH/本地会话转"后台保持"而不是断开。
    QVector<int> activeTabIds;
    for (const SessionEntry &entry : m_sessions) {
        if (!entry.view->canCloseImmediately())
            activeTabIds << entry.tabId;
    }

    // 设置页"通用 · 关闭有活动会话的窗口前确认"——默认 true，跟这个开关
    // 加进来之前的唯一行为(无条件弹清单)保持一致；关掉之后跳过弹窗，直接
    // 断开全部活动会话(不留后台)，即"不问了，都断开"。
    const bool confirmBeforeClose =
        QSettings().value(QStringLiteral("app/confirmCloseWithSessions"), true).toBool();

    if (!activeTabIds.isEmpty() && !confirmBeforeClose) {
        for (int tabId : activeTabIds)
            findSession(tabId)->view->disconnectSession();
    } else if (!activeTabIds.isEmpty()) {
        QVector<CloseSessionsDialog::Item> items;
        for (int tabId : activeTabIds) {
            SessionEntry *entry = findSession(tabId);
            items << CloseSessionsDialog::Item{SessionView::protocolCode(entry->view->protocol()),
                                                entry->view->tabTitle(), entry->view->supportsBackgroundKeepAlive()};
        }
        CloseSessionsDialog dialog(items, this);
        if (dialog.exec() != QDialog::Accepted)
            return false;

        const QVector<bool> disconnectFlags = dialog.disconnectFlags();
        // 先收集"要摘出去保留后台"的 tabId，不在下面这个循环里直接改
        // m_sessions——activeTabIds/findSession() 都还在读它，等这一轮
        // 处理完再统一移除，避免边遍历边改动容器。
        QVector<int> tabIdsToDetach;
        for (int i = 0; i < activeTabIds.size(); ++i) {
            SessionEntry *entry = findSession(activeTabIds[i]);
            if (disconnectFlags[i]) {
                // 断开——不能指望 WA_DeleteOnClose 把整棵 widget 树销毁时，
                // 协议客户端析构函数里那次自动触发的断开兜底(SPICE 那条
                // 路径实测会崩，见 core/sessionview.h 里
                // disconnectSession() 的注释)。
                entry->view->disconnectSession();
            } else {
                // 保留到后台——从这个窗口的子 widget 树里摘出来，
                // WA_DeleteOnClose 只会级联删除仍然是子 widget 的对象，
                // setParent(nullptr) 之后这个 view 不再是子对象，不会被
                // 一起销毁；hide() 防止它变成一个游离的顶层窗口意外弹出
                // 来。生命周期交给 main.cpp 的后台会话列表接手。
                entry->view->setParent(nullptr);
                entry->view->hide();
                emit sessionMovedToBackground(entry->view, entry->profileId);
                tabIdsToDetach << activeTabIds[i];
            }
        }
        for (int tabId : tabIdsToDetach) {
            for (int i = 0; i < m_sessions.size(); ++i) {
                if (m_sessions[i].tabId == tabId) {
                    m_sessions.removeAt(i);
                    break;
                }
            }
        }
    }
    return true;
}

void SessionWindow::handleFullscreenToggleRequested()
{
    if (m_fullscreenSessionActive)
        exitFullscreenSession();
    else
        enterFullscreenSession();
    // "仅全屏时抓取"要靠这一下——进全屏时焦点多半已经在画面上，不会再来
    // 一次 focusInEvent，抓取状态得显式推一把。
    if (SessionEntry *entry = findSession(m_activeTabId))
        entry->view->notifyFullscreenChanged();
}

void SessionWindow::enterFullscreenSession()
{
    if (m_fullscreenSessionActive)
        return;
    m_fullscreenSessionActive = true;
    m_wasMaximizedBeforeFullscreen = isMaximized();
    // 隐藏 TopBar：连带 tab 条和窗口控制按钮一起收起来，画面能真正铺满
    // 整个屏幕；退出的路径只剩悬浮工具条自己的"全屏"按钮(再点一次切回来)、
    // F11、或者断开连接(closeSessionTab() 里会在关掉当前全屏的这个 tab
    // 之前主动退出全屏)。tab 切换快捷键(Ctrl+0/1-9/Tab)在这期间被
    // handleGoToSessionIndex() 等几个方法各自的 m_fullscreenSessionActive
    // 判断挡住，不依赖"TopBar 藏起来了所以点不到"这一条(键盘快捷键不受
    // TopBar 是否可见影响，必须显式挡)。
    m_topBar->hide();
    // 状态栏跟 TopBar 一起藏起来，理由一样：真全屏要求画面铺满整个屏幕，
    // 底下露一条状态栏就不是"真"全屏了。
    // 用 setFullscreen() 而不是裸 hide()：全屏期间状态变化仍会走到
    // SessionStatusBar::setSessionInfo()，那里原来会 show() 把状态栏重新
    // 显示出来（RDP 在 Win7 上全屏自动重连时实测会这样）。
    m_statusBar->setFullscreen(true);
    // 真全屏时画面要铺满整个屏幕——之前留给阴影/拖拽缩放抓取区的那圈透明
    // 边距在这个状态下没有意义，收掉(退出时恢复)，不然远程画面四周会露出
    // 一圈桌面背景。
    m_outerLayout->setContentsMargins(0, 0, 0, 0);
    syncWindowShadow();
    showFullScreen();
}

void SessionWindow::exitFullscreenSession()
{
    if (!m_fullscreenSessionActive)
        return;
    m_fullscreenSessionActive = false;
    m_outerLayout->setContentsMargins(theme::kWindowShadowMargin, theme::kWindowShadowMargin,
                                       theme::kWindowShadowMargin, theme::kWindowShadowMargin);
    syncWindowShadow();
    showNormal();
    if (m_wasMaximizedBeforeFullscreen)
        showMaximized();
    m_topBar->show();
    // 退出全屏的这个 tab 一定是个会话 tab(连接 tab 不会进全屏)，状态栏
    // 应该已经有内容、只是被 enterFullscreenSession() hide() 掉了，重新
    // show() 出来就行，不用重新 setSessionInfo()。
    m_statusBar->setFullscreen(false);
    m_statusBar->show();
}


Qt::Edges SessionWindow::edgeAt(const QPoint &pos) const
{
    Qt::Edges edges;
    if (pos.x() <= kResizeMargin)
        edges |= Qt::LeftEdge;
    else if (pos.x() >= width() - kResizeMargin)
        edges |= Qt::RightEdge;
    if (pos.y() <= kResizeMargin)
        edges |= Qt::TopEdge;
    else if (pos.y() >= height() - kResizeMargin)
        edges |= Qt::BottomEdge;
    return edges;
}

bool SessionWindow::eventFilter(QObject *watched, QEvent *event)
{
    // 全屏/最大化状态下没有"边缘"这个概念，不处理。
    if (isMaximized())
        return QWidget::eventFilter(watched, event);

    auto *w = qobject_cast<QWidget *>(watched);
    // 只处理属于这个顶层窗口自己的子 widget 上发生的事件，避免误吞其它
    // 顶层窗口(比如以后 Phase 1 的新建连接对话框)上的点击。
    if (w == nullptr || w->window() != this)
        return QWidget::eventFilter(watched, event);

    if (event->type() == QEvent::MouseButtonPress && m_resizeEdges == Qt::Edges()) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::LeftButton) {
            const QPoint localPos = mapFromGlobal(mouseEvent->globalPosition().toPoint());
            const Qt::Edges edges = edgeAt(localPos);
            if (edges != Qt::Edges()) {
                m_resizeEdges = edges;
                m_resizeStartGeometry = geometry();
                m_resizeStartGlobalPos = mouseEvent->globalPosition().toPoint();
                return true;
            }
        }
    } else if (event->type() == QEvent::MouseMove && m_resizeEdges != Qt::Edges()) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (!(mouseEvent->buttons() & Qt::LeftButton)) {
            // 按键已经松开了但没能收到匹配的 release——直接在这里收尾，
            // 不让 m_resizeEdges 卡在非空状态(同一类问题 cmcc-spice-poc
            // 的 MainWindow 也处理过)。
            m_resizeEdges = Qt::Edges();
        } else {
            const QPoint delta = mouseEvent->globalPosition().toPoint() - m_resizeStartGlobalPos;
            QRect g = m_resizeStartGeometry;
            const int minW = qMax(minimumWidth(), 200);
            const int minH = qMax(minimumHeight(), 150);
            if (m_resizeEdges.testFlag(Qt::LeftEdge))
                g.setLeft(qMin(g.left() + delta.x(), g.right() - minW));
            if (m_resizeEdges.testFlag(Qt::RightEdge))
                g.setRight(qMax(g.right() + delta.x(), g.left() + minW));
            if (m_resizeEdges.testFlag(Qt::TopEdge))
                g.setTop(qMin(g.top() + delta.y(), g.bottom() - minH));
            if (m_resizeEdges.testFlag(Qt::BottomEdge))
                g.setBottom(qMax(g.bottom() + delta.y(), g.top() + minH));
            setGeometry(g);
            return true;
        }
    } else if (event->type() == QEvent::MouseMove && m_resizeEdges == Qt::Edges()) {
        // 没在拖拽，只是悬停——换成对应方向的缩放光标，让"这一圈能拖动
        // 缩放"这件事可被发现(无边框窗口没有系统自带的提示)。
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        const QPoint localPos = mapFromGlobal(mouseEvent->globalPosition().toPoint());
        setCursor(cursorForEdges(edgeAt(localPos)));
    } else if (event->type() == QEvent::MouseButtonRelease && m_resizeEdges != Qt::Edges()) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::LeftButton) {
            m_resizeEdges = Qt::Edges();
            return true;
        }
    }

    return QWidget::eventFilter(watched, event);
}


void SessionWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 只有停在连接 tab 时才抢焦点：从托盘恢复时如果正在终端会话里，不能把
    // 键盘输入从终端上抢走。
    if (m_topBar != nullptr && m_topBar->tabBar()->activeTab() == TabBar::kConnectionTabId
        && m_connectionManager != nullptr) {
        m_connectionManager->focusSearch();
    }
}


void SessionWindow::scheduleLayoutSave()
{
    if (m_layoutSaveTimer == nullptr) {
        m_layoutSaveTimer = new QTimer(this);
        m_layoutSaveTimer->setSingleShot(true);
        m_layoutSaveTimer->setInterval(300);
        connect(m_layoutSaveTimer, &QTimer::timeout, this, &SessionWindow::saveSessionLayoutNow);
    }
    m_layoutSaveTimer->start();
}

SessionLayout SessionWindow::sessionLayout() const
{
    SessionLayout layout;
    layout.geometry = saveGeometry();
    layout.maximized = isMaximized();
    layout.activeIndex = -1;
    const int activeTab = m_topBar->tabBar()->activeTab();
    for (const SessionEntry &entry : m_sessions) {
        const SessionView::Protocol protocol = entry.view->protocol();
        if (protocol != SessionView::Protocol::Local && protocol != SessionView::Protocol::Ssh)
            continue;
        SessionLayoutEntry item;
        item.profileId = entry.profileId != 0 ? entry.profileId : entry.sourceProfileId;
        item.sidePanel = entry.view->assistantVisible();
        if (entry.tabId == activeTab)
            layout.activeIndex = layout.tabs.size();
        layout.tabs.append(item);
    }
    return layout;
}

void SessionWindow::saveSessionLayoutNow()
{
    const SessionLayout layout = sessionLayout();
    QSettings settings;
    settings.setValue(QStringLiteral("session/lastSessionLayout"), layout.toJson());
    QStringList ids;
    for (const SessionLayoutEntry &entry : layout.tabs)
        ids << QString::number(entry.profileId);
    settings.setValue(QStringLiteral("session/lastSessionProfileIds"), ids);
}

void SessionWindow::restoreSessionLayout(const SessionLayout &layout)
{
    if (!layout.geometry.isEmpty())
        restoreGeometry(layout.geometry);
    if (layout.maximized)
        showMaximized();
    QVector<int> created;
    for (const SessionLayoutEntry &entry : layout.tabs) {
        const int before = m_sessions.size();
        if (entry.profileId == 0) {
            openLocalTerminal();
        } else {
            const auto profile = m_store->findProfile(entry.profileId);
            if (!profile.has_value() || profile->protocol != ConnectionProtocol::Ssh)
                continue;
            connectToProfile(entry.profileId);
        }
        if (m_sessions.size() > before) {
            SessionEntry &createdEntry = m_sessions.last();
            if (entry.sidePanel && createdEntry.view != nullptr)
                createdEntry.view->setAssistantVisible(true);
            created << createdEntry.tabId;
        }
    }
    if (layout.activeIndex >= 0 && layout.activeIndex < created.size())
        m_topBar->tabBar()->setActiveTab(created.at(layout.activeIndex));
}

void SessionWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    scheduleLayoutSave();
}

void SessionWindow::moveEvent(QMoveEvent *event)
{
    QWidget::moveEvent(event);
    scheduleLayoutSave();
}
