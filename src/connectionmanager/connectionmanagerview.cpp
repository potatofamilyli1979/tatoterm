#include "connectionmanager/connectionmanagerview.h"
#include "connectionmanager/sshconfigimportdialog.h"
#include "ssh/sshconfigparser.h"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QHash>
#include <QDialog>
#include <QIcon>
#include <QJsonObject>
#include <QPixmap>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QMessageBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "app/accountsyncdialog.h"
#include "app/badgedtoolbutton.h"
#include "app/conflictdialog.h"
#include "app/settingsdialog.h"
#include "app/upgradedialog.h"
#include "update/updateservice.h"
#include "app/batchrundialog.h"
#include "app/deploydialog.h"
#include "app/recordingsdialog.h"
#include "connectionmanager/connectiondialog.h"
#include "connectionmanager/detailpanel.h"
#include "connectionmanager/grouppanel.h"
#include "connectionmanager/hostlistview.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "knowledgebase/kbdocument.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/kbview.h"
#include "messages/directmessagedialog.h"
#include "messages/messagecenterdialog.h"
#include "messages/messagestore.h"
#include "style/theme.h"
#include "team/teamstore.h"
#include "team/teamview.h"

namespace {
// 图标栏那三个主视图图标是线框 SVG，这里把它当**蒙版**用、颜色现填：
// 同一份文件既能给"未选中（跟主题的文字色，深浅色不同）"用，也能给"选中
// （压在蓝底上的白色）"用，不必为每种颜色各存一份 SVG。
// 逐档生成 1x/2x/3x 位图加进同一个 QIcon，高 DPI 下不会糊（这台机器 DPR=2）。
QIcon tintedRailIcon(const QString &resourcePath, const QColor &color)
{
    constexpr int kLogical = 20; // 与 QSS 里 #IconRail QToolButton[railIcon] 的 iconSize 一致
    const QIcon base(resourcePath);
    QIcon icon;
    for (int dpr = 1; dpr <= 3; ++dpr) {
        QPixmap pm = base.pixmap(QSize(kLogical, kLogical), dpr);
        if (pm.isNull())
            continue;
        QPainter painter(&pm);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pm.rect(), color);
        icon.addPixmap(pm);
    }
    return icon;
}

// QMenu 的 QAction 图标：普通态跟正文色一致，选中态需要压在选择背景上。
// 浅/深色的选择背景都是 accent 蓝，用浅色图标；高对比度选择背景是黄，用黑。
QIcon menuIcon(const QString &resourcePath)
{
    const QColor normal = theme::highContrast() ? QColor(0xff, 0xff, 0xff) : theme::textAlpha(75);
    const QColor selected = theme::highContrast() ? QColor(0x00, 0x00, 0x00) : QColor(0xf2, 0xf2, 0xf3);
    QIcon icon;
    icon.addPixmap(tintedRailIcon(resourcePath, normal).pixmap(20), QIcon::Normal);
    icon.addPixmap(tintedRailIcon(resourcePath, selected).pixmap(20), QIcon::Selected);
    icon.addPixmap(tintedRailIcon(resourcePath, selected).pixmap(20), QIcon::Active);
    return icon;
}
} // namespace

ConnectionManagerView::ConnectionManagerView(ProfileStore *store, CredentialStore *credentials,
                                             SyncClient *syncClient, KbDocumentStore *kbStore, TrustStore *trustStore,
                                             QWidget *parent)
    : QWidget(parent), m_store(store), m_credentials(credentials), m_syncClient(syncClient), m_kbStore(kbStore),
      m_trustStore(trustStore)
{
    // Phase 9(共享/团队/消息中心/升级)：TeamStore/MessageStore 都是纯内存
    // 模拟数据，这个类自己 new/持有，不用像 KbDocumentStore 那样由
    // SessionWindow 传进来——见头文件的说明。
    m_teamStore = new TeamStore(this);
    m_messageStore = new MessageStore(m_teamStore, this);

    // Phase 8c：把知识库/团队/消息接进真实的账号同步——m_syncClient/m_kbStore
    // 这两个指针本来就是构造函数参数传进来的，m_teamStore/m_messageStore
    // 刚 new 完，四个都齐了。UI 层完全感知不到这一步，见
    // src/core/syncclient.h、src/team/teamstore.h、
    // src/messages/messagestore.h 的类注释。
    m_syncClient->attachKbStore(m_kbStore);
    m_syncClient->attachTeamStore(m_teamStore);
    m_syncClient->attachMessageStore(m_messageStore);
    m_teamStore->attachSyncClient(m_syncClient);
    m_messageStore->attachSyncClient(m_syncClient);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 图标栏 ----
    // "最近 7 天"/"收藏"已经是 GroupPanel 自己的两行(点了同样能筛选)，
    // 图标栏上再放两个功能重复的按钮没有意义，这里不做——设计稿里这两个
    // 位置的方案不采用，Phase 9 设计稿新画的顺序也一样不恢复这两个图标。
    // 上半部分是"连接"/"知识库"/"团队"三个互斥的主区视图切换；下半部分是
    // "消息"/"升级"(条件可见)/"账号"/"设置"几个弹窗入口。尺寸/hover/checked
    // 底色都交给 assets/qss 里的 #IconRail 规则。
    auto *iconRail = new QWidget(this);
    iconRail->setFixedWidth(theme::kIconRailWidth);
    iconRail->setAttribute(Qt::WA_StyledBackground, true);
    iconRail->setObjectName(QStringLiteral("IconRail"));
    auto *railLayout = new QVBoxLayout(iconRail);
    railLayout->setContentsMargins(0, theme::kSpace3(), 0, theme::kSpace3());
    railLayout->setSpacing(theme::kSpace1());

    m_kbView = new KbView(m_kbStore, m_teamStore, m_syncClient, this);
    connect(m_kbView, &KbView::privateMessageRequested, this, &ConnectionManagerView::openDirectMessageDialog);
    m_teamView = new TeamView(m_teamStore, m_messageStore, this);
    connect(m_teamView, &TeamView::openMessageCenterRequested, this, &ConnectionManagerView::openMessageCenter);

    // "连接"/"知识库"/"团队"互斥——点哪个，m_mainStack 就切到对应主区内容；
    // "连接"顺带把筛选重置回全部主机(延续原来单一视图时就有的行为)。
    auto *viewGroup = new QButtonGroup(this);
    viewGroup->setExclusive(true);
    auto *connectionsButton = m_connectionsButton = new QToolButton(iconRail);
    connectionsButton->setCheckable(true);
    connectionsButton->setChecked(true);
    // 图标是 SVG（:/icons/link.svg），不是字形——原来是 ⌂：语义不直观，而且
    // 它在字体里的墨迹只有 11x14，跟旁边 18x18 的图标比明显偏小。图标本身在
    // refreshRailIcons() 里着色后设上去（要跟选中态/深浅色一起变）。
    connectionsButton->setToolTip(tr("连接"));
    connectionsButton->setAccessibleName(tr("连接"));
    connectionsButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(connectionsButton);
    connect(connectionsButton, &QToolButton::clicked, this, [this]() {
        m_mainStack->setCurrentIndex(0);
        m_groupPanel->selectFilter(HostFilter{HostFilter::Kind::All, {}});
    });
    railLayout->addWidget(connectionsButton, 0, Qt::AlignHCenter);

    m_kbButton = new BadgedToolButton(iconRail);
    m_kbButton->setCheckable(true);
    // 🎓 换成线框毕业帽 SVG（:/icons/graduation-cap.svg）——原来的 ▤(U+25A4)
    // 跟"列表/文件夹"也分不清。
    m_kbButton->setToolTip(tr("知识库"));
    m_kbButton->setAccessibleName(tr("知识库"));
    m_kbButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(m_kbButton);
    connect(m_kbButton, &QToolButton::clicked, this, &ConnectionManagerView::switchToKnowledgeBaseView);
    railLayout->addWidget(m_kbButton, 0, Qt::AlignHCenter);

    m_teamButton = new QToolButton(iconRail);
    m_teamButton->setCheckable(true);
    // 线框双人 SVG（:/icons/users.svg）——原来的 ☺ 是"笑脸"，看不出是团队。
    m_teamButton->setToolTip(tr("团队"));
    m_teamButton->setAccessibleName(tr("团队"));
    m_teamButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(m_teamButton);
    connect(m_teamButton, &QToolButton::clicked, this, &ConnectionManagerView::switchToTeamView);
    railLayout->addWidget(m_teamButton, 0, Qt::AlignHCenter);

    railLayout->addStretch(1);

    // 三个主视图图标是 SVG（颜色由 refreshRailIcons() 填）：建好后先刷一次，
    // 之后选中态变化跟着 viewGroup 走（深浅色切换走 changeEvent()）。
    connect(viewGroup, &QButtonGroup::buttonToggled, this,
            [this](QAbstractButton *, bool) { refreshRailIcons(); });
    refreshRailIcons();

    // ---- 工具/消息/升级/账号/设置(下半部分，弹窗入口) ----
    // 片段和录制不是顶层视图，不各占一个图标；合并成一个「工具」菜单，
    // 避免图标栏从 8 个膨胀到 11 个、把导航层级搞混。
    m_toolsButton = new QToolButton(iconRail);
    m_toolsButton->setToolTip(tr("工具"));
    m_toolsButton->setAccessibleName(tr("工具"));
    m_toolsButton->setCursor(Qt::PointingHandCursor);
    auto *toolsMenu = new QMenu(m_toolsButton);
    QAction *snippetsAction = toolsMenu->addAction(tr("命令片段…"));
    snippetsAction->setData(QStringLiteral(":/icons/snippet.svg"));
    connect(snippetsAction, &QAction::triggered, this, &ConnectionManagerView::commandSnippetsRequested);
    QAction *teamSnippetsAction = toolsMenu->addAction(tr("团队片段…"));
    teamSnippetsAction->setData(QStringLiteral(":/icons/users.svg"));
    connect(teamSnippetsAction, &QAction::triggered, this, &ConnectionManagerView::teamSnippetsRequested);
    toolsMenu->addSeparator();
    QAction *recordingsAction = toolsMenu->addAction(tr("会话录制…"));
    recordingsAction->setData(QStringLiteral(":/icons/record.svg"));
    connect(recordingsAction, &QAction::triggered, this, &ConnectionManagerView::showRecordings);
    m_toolsButton->setMenu(toolsMenu);
    m_toolsButton->setPopupMode(QToolButton::InstantPopup);
    railLayout->addWidget(m_toolsButton, 0, Qt::AlignHCenter);
    refreshToolsMenuIcons();

    m_messageButton = new BadgedToolButton(iconRail);
    m_messageButton->setToolTip(tr("消息"));
    m_messageButton->setAccessibleName(tr("消息"));
    m_messageButton->setCursor(Qt::PointingHandCursor);
    connect(m_messageButton, &QToolButton::clicked, this, &ConnectionManagerView::openMessageCenter);
    railLayout->addWidget(m_messageButton, 0, Qt::AlignHCenter);

    // 私信跟"消息"分开：消息是系统/团队通知（本地合成的 MessageStore），
    // 私信是两个人之间真正的来往（服务端 /api/messages/）。混在一个入口里
    // 会让"未读数"变成两种语义相加，用户分不清哪条需要回。
    m_dmButton = new BadgedToolButton(iconRail);
    m_dmButton->setToolTip(tr("私信"));
    m_dmButton->setAccessibleName(tr("私信"));
    m_dmButton->setCursor(Qt::PointingHandCursor);
    connect(m_dmButton, &QToolButton::clicked, this, [this]() { openDirectMessageDialog(); });
    railLayout->addWidget(m_dmButton, 0, Qt::AlignHCenter);

    m_upgradeButton = new BadgedToolButton(iconRail);
    m_upgradeButton->setToolTip(tr("升级"));
    m_upgradeButton->setAccessibleName(tr("升级"));
    m_upgradeButton->setCursor(Qt::PointingHandCursor);
    m_upgradeButton->setBadgeDot(true);
    // 只有真的查到了可升级的版本才显示（UpdateService 已经按"跳过此版本"过滤
    // 过）。原来这里默认可见，因为那时升级整个是本地模拟、"永远有新版本"。
    m_upgradeButton->setVisible(UpdateService::instance()->available().isValid());
    connect(UpdateService::instance(), &UpdateService::availabilityChanged, m_upgradeButton,
            &QWidget::setVisible);
    connect(m_upgradeButton, &QToolButton::clicked, this, &ConnectionManagerView::openUpgradeDialog);
    railLayout->addWidget(m_upgradeButton, 0, Qt::AlignHCenter);

    m_accountButton = new BadgedToolButton(iconRail);
    m_accountButton->setAccessibleName(tr("账号与同步"));
    m_accountButton->setCursor(Qt::PointingHandCursor);
    connect(m_accountButton, &QToolButton::clicked, this, [this]() {
        auto *dialog = new AccountSyncDialog(m_syncClient, m_store, m_kbStore, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    railLayout->addWidget(m_accountButton, 0, Qt::AlignHCenter);

    auto *settingsButton = m_settingsButton = new QToolButton(iconRail);
    settingsButton->setToolTip(tr("设置"));
    settingsButton->setAccessibleName(tr("设置"));
    settingsButton->setCursor(Qt::PointingHandCursor);
    connect(settingsButton, &QToolButton::clicked, this, [this]() { openSettingsDialog(); });
    railLayout->addWidget(settingsButton, 0, Qt::AlignHCenter);

    // 下半部分这几个也是 SVG 图标（跟上面三个同一套着色），一起刷新。
    refreshRailIcons();

    root->addWidget(iconRail);

    connect(m_syncClient, &SyncClient::loginFinished, this, [this](bool, const QString &) {
        refreshAccountIcon();
        refreshDmIcon();
    });
    connect(m_syncClient, &SyncClient::logoutFinished, this, [this]() {
        refreshAccountIcon();
        refreshDmIcon();
    });
    connect(m_syncClient, &SyncClient::syncFinished, this, [this](bool, const QString &) {
        refreshAccountIcon();
        refreshDmIcon();
        // 一轮同步会把远端改过的连接/分组/标签直接写进本地 SQLite，而
        // ProfileStore 不是 QObject、根本没有变更信号（团队/消息/知识库那三个
        // store 有，见它们各自的 notifyRemoteChangesApplied()），所以"另一台
        // 设备/网页上改了连接"这件事只能在这里显式重载一次——不重载的话，新增/
        // 改名/删除的连接到用户手动改一次列表（或重新打开窗口）才会出现。
        // refreshAll() 就是为"数据变了、但不是本类自己的对话框改的"准备的入口
        // （SessionWindow 写 last_connected_at 之后也用它），内部重读分组计数/
        // 主机列表/详情面板，并且保留当前选中行（HostListView 按 id 记选中）。
        // 不带 ok 判断：哪怕这一轮只在某一段失败了，之前几段 pull 落地的东西也
        // 已经在库里了。
        refreshAll();
    });
    connect(m_syncClient, &SyncClient::profileUpdated, this, [this]() { refreshAccountIcon(); });
    // 冲突策略是"每次询问"时，一轮同步跑完如果有冲突就在这里弹
    // ConflictDialog——见 SyncClient::finishSync() 的"事后补确认"设计。
    connect(m_syncClient, &SyncClient::conflictsPending, this,
            [this](const QVector<SyncClient::ConflictItem> &items) {
                auto *dialog = new ConflictDialog(items, this);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->show();
            });
    refreshAccountIcon();

    connect(m_messageStore, &MessageStore::messagesChanged, this, &ConnectionManagerView::refreshMessageIcon);
    refreshMessageIcon();
    refreshDmIcon();

    // ---- "连接"页：GroupPanel+HostListView+DetailPanel 包成一个 page，跟
    // m_kbView/m_teamView 一起放进 m_mainStack，由 IconRail 的三个按钮切换。
    m_connectionsPage = new QWidget(this);
    auto *connectionsLayout = new QHBoxLayout(m_connectionsPage);
    connectionsLayout->setContentsMargins(0, 0, 0, 0);
    connectionsLayout->setSpacing(0);

    m_groupPanel = new GroupPanel(m_store, m_connectionsPage);
    connect(m_groupPanel, &GroupPanel::groupDeleteRequested, this,
            &ConnectionManagerView::handleGroupDeleteRequested);
    connect(m_groupPanel, &GroupPanel::filterChanged, this, [this](const HostFilter &filter) {
        m_hostList->setFilter(filter);
    });
    connectionsLayout->addWidget(m_groupPanel);

    // ---- 主机列表 ----
    m_hostList = new HostListView(m_store, m_connectionsPage);
    connect(m_hostList, &HostListView::newConnectionRequested, this, &ConnectionManagerView::handleNewConnection);
    connect(m_hostList, &HostListView::newLocalTerminalRequested, this,
            &ConnectionManagerView::newLocalTerminalRequested);
    connect(m_hostList, &HostListView::importSshConfigRequested, this,
            &ConnectionManagerView::importSshConfig);
    connect(m_hostList, &HostListView::batchRunRequested, this, &ConnectionManagerView::showBatchRun);
    connect(m_hostList, &HostListView::deployRequested, this, &ConnectionManagerView::showDeploy);
    connect(m_hostList, &HostListView::selectionChanged, this, &ConnectionManagerView::handleSelectionChanged);
    // 星标列点了一下：列表自己已经重建过了，这里只把左侧"收藏"那一行的
    // 计数重新算一遍（GroupPanel::reload() 不重置当前筛选项）。
    connect(m_hostList, &HostListView::favoriteToggled, this, [this]() { m_groupPanel->reload(); });
    connect(m_hostList, &HostListView::editRequested, this, &ConnectionManagerView::handleEditRequested);
    connect(m_hostList, &HostListView::deleteRequested, this, &ConnectionManagerView::handleDeleteRequested);
    connect(m_hostList, &HostListView::connectRequested, this, [this](qint64 profileId) {
        if (m_connectedIds.contains(profileId))
            emit switchToTabRequested(profileId);
        else
            emit connectProfileRequested(profileId);
    });
    connectionsLayout->addWidget(m_hostList, 1);

    // ---- 详情面板 ----
    m_detailPanel = new DetailPanel(m_store, m_connectionsPage);
    connect(m_detailPanel, &DetailPanel::connectRequested, this, [this]() {
        if (!m_selectedProfile.has_value())
            return;
        if (m_connectedIds.contains(m_selectedProfile->id))
            emit switchToTabRequested(m_selectedProfile->id);
        else
            emit connectProfileRequested(m_selectedProfile->id);
    });
    connect(m_detailPanel, &DetailPanel::connectAgainRequested, this, [this]() {
        if (m_selectedProfile.has_value())
            emit connectAgainRequested(m_selectedProfile->id);
    });
    connect(m_detailPanel, &DetailPanel::editRequested, this, [this]() {
        if (m_selectedProfile.has_value())
            handleEditRequested(m_selectedProfile->id);
    });
    connect(m_detailPanel, &DetailPanel::deleteRequested, this, [this]() {
        if (m_selectedProfile.has_value())
            handleDeleteRequested(m_selectedProfile->id);
    });
    connectionsLayout->addWidget(m_detailPanel);

    m_mainStack = new QStackedWidget(this);
    m_mainStack->addWidget(m_connectionsPage); // index 0
    m_mainStack->addWidget(m_kbView);          // index 1
    m_mainStack->addWidget(m_teamView);        // index 2
    root->addWidget(m_mainStack, 1);

    connect(m_kbStore, &KbDocumentStore::documentsChanged, m_kbView, &KbView::refresh);
    connect(m_kbStore, &KbDocumentStore::documentsChanged, this, &ConnectionManagerView::refreshKbIcon);
    refreshKbIcon();
}

void ConnectionManagerView::switchToKnowledgeBaseView()
{
    m_mainStack->setCurrentIndex(1);
    m_kbButton->setChecked(true);
    m_kbView->refresh();
}

void ConnectionManagerView::switchToTeamView()
{
    m_mainStack->setCurrentIndex(2);
    m_teamButton->setChecked(true);
    m_teamView->refresh();
}

void ConnectionManagerView::openKnowledgeBaseWithNewDocument(const QString &sourceHost, const QString &content)
{
    switchToKnowledgeBaseView();
    m_kbView->createDocumentFromHost(sourceHost, content);
}

void ConnectionManagerView::openKnowledgeDocument(const QString &documentId)
{
    switchToKnowledgeBaseView();
    m_kbView->openDocument(documentId);
}

void ConnectionManagerView::openKnowledgeBase()
{
    switchToKnowledgeBaseView();
}

void ConnectionManagerView::openKnowledgeBaseWithContent(const QString &title, const QString &markdown)
{
    switchToKnowledgeBaseView();
    m_kbView->createDocumentWithContent(title, markdown);
}

void ConnectionManagerView::newConnection()
{
    handleNewConnection();
}

void ConnectionManagerView::showBatchRun()
{
    BatchRunDialog dialog(m_store, m_credentials, this);
    dialog.exec();
}

void ConnectionManagerView::showRecordings()
{
    RecordingsDialog dialog(this);
    dialog.exec();
}

void ConnectionManagerView::showDeploy()
{
    DeployDialog dialog(m_store, m_credentials, this);
    bool wantAiSettings = false;
    connect(&dialog, &DeployDialog::aiSettingsRequested, &dialog, [&wantAiSettings]() {
        wantAiSettings = true;
    });
    dialog.exec();
    if (wantAiSettings) {
        // 部署面板已经关了，再打开设置；页面名跟 SettingsDialog 里
        // m_pageNames 用的是同一个 tr 上下文。
        openSettingsDialog(QCoreApplication::translate("SettingsDialog", "AI 助手"));
    }
}

void ConnectionManagerView::setConnectedProfileIds(const QSet<qint64> &ids)
{
    m_connectedIds = ids;
    m_hostList->setConnectedProfileIds(ids);
    if (m_selectedProfile.has_value())
        m_detailPanel->setConnected(ids.contains(m_selectedProfile->id));
}

void ConnectionManagerView::handleSelectionChanged()
{
    m_selectedProfile = m_hostList->selectedProfile();
    m_detailPanel->setProfile(m_selectedProfile);
    m_detailPanel->setConnected(m_selectedProfile.has_value() && m_connectedIds.contains(m_selectedProfile->id));
}

void ConnectionManagerView::refreshRailIcons()
{
    // 未选中：跟一栏文字同一个色（text 60%，深浅色自动不同）；
    // 选中：压在 #5980a6 上，用与 QSS `:checked { color: #f2f2f3; }` 一致的浅色。
    const QColor idle = theme::highContrast() ? QColor(0xff, 0xff, 0xff) : theme::textAlpha(60);
    const QColor active = theme::highContrast() ? QColor(0x00, 0x00, 0x00) : QColor(0xf2, 0xf2, 0xf3);
    const auto apply = [&idle, &active](QToolButton *button, const QString &path) {
        if (button == nullptr)
            return;
        button->setIcon(tintedRailIcon(path, button->isChecked() ? active : idle));
    };
    apply(m_connectionsButton, QStringLiteral(":/icons/link.svg"));
    apply(m_kbButton, QStringLiteral(":/icons/graduation-cap.svg"));
    apply(m_teamButton, QStringLiteral(":/icons/users.svg"));
    apply(m_toolsButton, QStringLiteral(":/icons/tools.svg"));
    // 下半部分这几个不是 checkable（都是弹窗入口），所以 isChecked() 恒为 false、
    // 永远用未选中色——这正是想要的。
    apply(m_messageButton, QStringLiteral(":/icons/message.svg"));
    apply(m_dmButton, QStringLiteral(":/icons/chat.svg"));
    apply(m_upgradeButton, QStringLiteral(":/icons/upgrade.svg"));
    apply(m_settingsButton, QStringLiteral(":/icons/settings.svg"));
}

void ConnectionManagerView::refreshToolsMenuIcons()
{
    if (m_toolsButton == nullptr || m_toolsButton->menu() == nullptr)
        return;
    for (QAction *action : m_toolsButton->menu()->actions()) {
        const QString path = action->data().toString();
        if (!path.isEmpty())
            action->setIcon(menuIcon(path));
    }
}

void ConnectionManagerView::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
        refreshRailIcons();
        refreshToolsMenuIcons();
        // 账号图标不归 refreshRailIcons() 管（它跟着登录状态/头像走），
        // 但未登录时用的也是蒙版 SVG，深浅色切换同样要重刷。
        refreshAccountIcon();
    }
}

void ConnectionManagerView::handleNewConnection()
{
    ConnectionDialog dialog(m_store, m_credentials, this);
    if (dialog.exec() == QDialog::Accepted) {
        refreshAll();
        if (dialog.connectAfterSave())
            emit connectProfileRequested(dialog.savedProfile().id);
    }
}

void ConnectionManagerView::handleEditRequested(qint64 profileId)
{
    const auto profile = m_store->findProfile(profileId);
    if (!profile.has_value())
        return;
    ConnectionDialog dialog(m_store, m_credentials, this);
    dialog.setEditingProfile(*profile);
    if (dialog.exec() == QDialog::Accepted) {
        refreshAll();
        if (dialog.connectAfterSave())
            emit connectProfileRequested(dialog.savedProfile().id);
    }
}

void ConnectionManagerView::handleDeleteRequested(qint64 profileId)
{
    const auto profile = m_store->findProfile(profileId);
    if (!profile.has_value())
        return;

    QString target;
    if (profile->protocol == ConnectionProtocol::Local) {
        target = tr("本地终端");
    } else if (!profile->username.isEmpty()) {
        target = QStringLiteral("%1@%2:%3").arg(profile->username, profile->host).arg(profile->port);
    } else {
        target = QStringLiteral("%1:%2").arg(profile->host).arg(profile->port);
    }

    QString text = tr("确定要删除连接“%1”吗？\n\n%2\n\n删除后无法恢复。").arg(profile->name, target);
    if (m_connectedIds.contains(profileId))
        text += tr("\n\n这台主机当前有会话开着，删除后会一并关闭。");

    // 默认按钮是"否"：删除不可撤销，不能手滑回车就没了。
    const auto reply = QMessageBox::question(this, tr("删除连接"), text, QMessageBox::Yes | QMessageBox::No,
                                              QMessageBox::No);
    if (reply != QMessageBox::Yes)
        return;

    if (!m_store->removeProfile(profileId)) {
        QMessageBox::warning(this, tr("删除失败"), m_store->errorString());
        return;
    }
    // 先把这条 profile 名下的 tab 收掉，再刷新列表——反过来的话中间会有一瞬
    // 列表里已经没有它、tab 还挂着"重连"入口指向一条不存在的记录。
    emit profileDeleted(profileId);
    refreshAll();
}

void ConnectionManagerView::handleGroupDeleteRequested(qint64 groupId, const QString &name, int profileCount,
                                                          int subGroupCount)
{
    QString text = tr("确定要删除分组“%1”吗？\n\n").arg(name);
    if (subGroupCount > 0) {
        text += tr("%1 个子分组会一并删除，组内 %2 台连接会移到「未分组」。")
                    .arg(subGroupCount)
                    .arg(profileCount);
    } else if (profileCount > 0) {
        text += tr("组内 %1 台连接会移到「未分组」。").arg(profileCount);
    } else {
        text += tr("这个分组是空的。");
    }
    text += tr("\n\n删除后无法恢复。");

    const auto reply = QMessageBox::question(this, tr("删除分组"), text, QMessageBox::Yes | QMessageBox::No,
                                              QMessageBox::No);
    if (reply != QMessageBox::Yes)
        return;

    if (!m_store->removeGroup(groupId)) {
        QMessageBox::warning(this, tr("删除失败"), m_store->errorString());
        return;
    }
    // 如果当前正筛着这个分组，GroupPanel::reload() 会发现它已经不在了，
    // 自动退回"全部主机"并发一次 filterChanged。
    refreshAll();
}

void ConnectionManagerView::refreshAll()
{
    m_groupPanel->reload();
    m_hostList->reload();
    handleSelectionChanged();
}

void ConnectionManagerView::refreshHostFacts()
{
    m_hostList->reload();
    handleSelectionChanged();
}

namespace {
// 把头像裁成圆形并缩放到指定边长。
//
// 直接把原图塞进 QIcon 会得到一个方角的、按原始尺寸缩放的图——头像在这类
// 图标栏里的惯例是圆形，方角看起来像贴了张图片而不是一个头像位。
// Qt 没有现成的"圆形裁剪"API，标准做法就是画到一张带 alpha 的 QPixmap 上、
// 用 QPainterPath 做裁剪区，再开抗锯齿。
QPixmap roundedAvatar(const QPixmap &source, int side)
{
    if (source.isNull() || side <= 0)
        return {};
    // 按短边等比缩放再居中裁切，避免非正方形头像被拉变形。
    const QPixmap scaled =
        source.scaled(side, side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QPixmap out(side, side);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addEllipse(0, 0, side, side);
    painter.setClipPath(clip);
    painter.drawPixmap((side - scaled.width()) / 2, (side - scaled.height()) / 2, scaled);
    return out;
}
} // namespace

void ConnectionManagerView::refreshAccountIcon()
{
    const bool loggedIn = m_syncClient->isLoggedIn();
    const QString email = m_syncClient->currentEmail();
    const QString nickname = m_syncClient->currentNickname();
    const QString initialSource = nickname.isEmpty() ? email : nickname;

    // 有头像就显示头像，没有才退回首字母。头像是用户在网页账号管理页上传的，
    // 由 SyncClient 拉下来并缓存(见 syncclient.cpp fetchAvatar())——拿不到的
    // 情况很多(没设过、还没下载完、断网)，所以这里必须两条路都走得通，不能
    // 假设一定有图。
    const QPixmap avatar = loggedIn ? m_syncClient->currentAvatar() : QPixmap();
    if (!avatar.isNull()) {
        const int side = qRound(m_accountButton->iconSize().width() * 1.0);
        m_accountButton->setText(QString());
        m_accountButton->setIcon(QIcon(roundedAvatar(avatar, side)));
    } else if (loggedIn && !initialSource.isEmpty()) {
        // 登录了但还没拿到头像：显示首字母。这是"内容"不是图标，所以保留文字。
        m_accountButton->setIcon(QIcon());
        m_accountButton->setText(initialSource.left(1).toUpper());
    } else {
        // 未登录：人像线框图标（跟这一栏其它图标同一套蒙版着色）。
        m_accountButton->setText(QString());
        m_accountButton->setIcon(
            tintedRailIcon(QStringLiteral(":/icons/account.svg"), theme::textAlpha(60)));
    }
    m_accountButton->setToolTip(loggedIn ? tr("账号与同步 · %1").arg(nickname.isEmpty() ? email : nickname)
                                          : tr("账号与同步(未登录)"));

    int pending = 0;
    if (loggedIn) {
        const qint64 since = m_syncClient->lastSyncedAt();
        pending = m_store->groupsChangedSince(since).size() + m_store->profilesChangedSince(since).size() +
            m_store->tagsChangedSince(since).size();
    }
    m_accountButton->setBadgeCount(pending);
}

void ConnectionManagerView::refreshMessageIcon()
{
    m_messageButton->setBadgeCount(m_messageStore->unreadCount());
}

void ConnectionManagerView::refreshKbIcon()
{
    bool anyUnsynced = false;
    for (const KbDocument &doc : m_kbStore->listDocuments()) {
        if (doc.unsynced()) {
            anyUnsynced = true;
            break;
        }
    }
    m_kbButton->setBadgeDot(anyUnsynced);
}

void ConnectionManagerView::openMessageCenter()
{
    auto *dialog = new MessageCenterDialog(m_messageStore, m_teamStore, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &MessageCenterDialog::openUpgradeRequested, this, &ConnectionManagerView::openUpgradeDialog);
    connect(dialog, &MessageCenterDialog::switchToTeamRequested, this,
            [this](const QString &) { switchToTeamView(); });
    connect(dialog, &MessageCenterDialog::openKbDocumentRequested, this,
            &ConnectionManagerView::switchToKnowledgeBaseView);
    // 协助消息上的"接受并加入"：具体动作（拉待处理邀请、开接受对话框、开协助 tab）
    // 要 SyncClient 与 SessionWindow 一起才做得成，这里只往上转一道。
    connect(dialog, &MessageCenterDialog::assistAcceptRequested, this,
            &ConnectionManagerView::assistAcceptRequested);
    dialog->show();
}

void ConnectionManagerView::openDirectMessageDialog(qint64 userId, const QString &name)
{
    if (m_dmDialog.isNull()) {
        m_dmDialog = new DirectMessageDialog(m_syncClient, m_teamStore, this);
        m_dmDialog->setAttribute(Qt::WA_DeleteOnClose);
        // QPointer 在窗口销毁时自动置空；这里用 finished 而不是 destroyed 刷
        // 角标——父窗口析构时子窗口也会销毁，那时候 m_dmButton 可能已经没了。
        connect(m_dmDialog, &QDialog::finished, this, [this]() { refreshDmIcon(); });
        connect(m_dmDialog, &DirectMessageDialog::threadsChanged, this, &ConnectionManagerView::refreshDmIcon);
    }
    if (userId > 0)
        m_dmDialog->openWithUser(userId, name);
    else {
        m_dmDialog->show();
        m_dmDialog->raise();
        m_dmDialog->activateWindow();
    }
}

void ConnectionManagerView::refreshDmIcon()
{
    if (m_dmButton == nullptr || m_syncClient == nullptr || !m_syncClient->isLoggedIn()) {
        if (m_dmButton != nullptr)
            m_dmButton->setBadgeCount(0);
        return;
    }
    QPointer<ConnectionManagerView> self(this);
    m_syncClient->apiGet(QStringLiteral("/api/messages/unread/"),
                         [self](bool ok, const QJsonObject &payload, const QString &) {
                             if (self == nullptr || self->m_dmButton == nullptr)
                                 return;
                             self->m_dmButton->setBadgeCount(
                                 ok ? payload.value(QStringLiteral("count")).toInt() : 0);
                         });
}

void ConnectionManagerView::openUpgradeDialog()
{
    const ReleaseInfo info = UpdateService::instance()->available();
    if (!info.isValid()) {
        // 从消息中心点进来、但此刻并没有已知的新版本：去查一次，结果由
        // availabilityChanged 驱动左栏图标，用户点图标再看。
        UpdateService::instance()->checkNow(true);
        return;
    }
    // 单实例：已经开着就提到前面，不新开一个（见 UpgradeDialog::present 的注释）。
    UpgradeDialog::present(info, this);
}

void ConnectionManagerView::openSettingsDialog(const QString &page)
{
    auto *dialog = new SettingsDialog(m_store, m_credentials, m_syncClient, m_trustStore, m_kbStore, m_teamStore, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (!page.isEmpty())
        dialog->selectPage(page);
    dialog->show();
}


void ConnectionManagerView::focusSearch()
{
    if (m_hostList != nullptr)
        m_hostList->focusSearch();
}


void ConnectionManagerView::importSshConfig()
{
    QString path = sshconfigparser::defaultConfigPath();
    QVector<SshConfigHost> hosts;
    QFile file(path);
    if (!file.exists()) {
        // macOS 默认不会创建 ~/.ssh/config，第一次用的用户看到"没有可导入的
        // Host"会以为程序坏了。这里直接说清楚，并允许选一份别的配置文件
        // （比如从旧机器拷过来的、或者 ~/.ssh/config.d/ 里的）。
        QMessageBox box(QMessageBox::Information, tr("没有 SSH 配置"),
                        tr("没有找到 %1。\n\n"
                           "macOS 默认不会创建这个文件；你可以在终端执行 "
                           "`mkdir -p ~/.ssh && touch ~/.ssh/config`，在文件里加上 Host 后再导入，"
                           "或者选择另一份 SSH 配置文件。")
                            .arg(path),
                        QMessageBox::NoButton, this);
        QPushButton *choose = box.addButton(tr("选择配置文件…"), QMessageBox::AcceptRole);
        box.addButton(tr("取消"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != static_cast<QAbstractButton *>(choose))
            return;
        path = QFileDialog::getOpenFileName(this, tr("选择 SSH 配置文件"), QDir::homePath(),
                                            tr("SSH config (config*);;所有文件 (*)"));
        if (path.isEmpty())
            return;
        file.setFileName(path);
    }
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
        hosts = sshconfigparser::parse(QString::fromUtf8(file.readAll()), QDir::homePath());

    SshConfigImportDialog dialog(hosts, path, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QVector<SshConfigHost> selected = dialog.selectedHosts();
    if (selected.isEmpty())
        return;

    // 已有连接也进 alias 表，ProxyJump 可以指向一条早就存在的连接。
    QHash<QString, qint64> aliasToId;
    for (const ConnectionProfile &profile : m_store->listProfiles())
        aliasToId.insert(profile.name.toLower(), profile.id);

    QVector<QPair<qint64, QString>> jumps;
    for (const SshConfigHost &host : selected) {
        if (aliasToId.contains(host.alias.toLower()))
            continue; // 同名连接已存在，跳过而不是覆盖
        ConnectionProfile profile;
        profile.name = host.alias;
        profile.protocol = ConnectionProtocol::Ssh;
        profile.host = host.hostName;
        profile.port = host.port > 0 ? static_cast<quint16>(host.port) : 22;
        profile.username = host.user;
        if (!host.identityFile.isEmpty()) {
            profile.authMethod = SshAuthMethod::PrivateKey;
            profile.privateKeyPath = host.identityFile;
        }
        const qint64 id = m_store->addProfile(profile);
        aliasToId.insert(host.alias.toLower(), id);
        if (!host.proxyJump.isEmpty())
            jumps.append({id, host.proxyJump});
    }

    // 第二遍再回填跳板机：Import 表里后面的 Host 可能引用前面的 Host。
    for (const auto &entry : jumps) {
        QString target = entry.second;
        if (const int at = target.lastIndexOf(QLatin1Char('@')); at >= 0)
            target = target.mid(at + 1);
        if (target.startsWith(QLatin1Char('['))) {
            const int close = target.indexOf(QLatin1Char(']'));
            if (close > 0)
                target = target.mid(1, close - 1);
        } else if (const int colon = target.lastIndexOf(QLatin1Char(':')); colon > 0
                   && target.indexOf(QLatin1Char(':')) == colon) {
            target = target.left(colon);
        }
        const auto it = aliasToId.constFind(target.toLower());
        if (it == aliasToId.constEnd())
            continue;
        auto profile = m_store->findProfile(entry.first);
        if (!profile)
            continue;
        profile->jumpHostId = it.value();
        m_store->updateProfile(*profile);
    }

    m_hostList->reload();
}
