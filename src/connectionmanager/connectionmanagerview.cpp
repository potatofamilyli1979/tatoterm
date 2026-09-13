#include "connectionmanager/connectionmanagerview.h"

#include <QPainter>
#include <QPainterPath>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "app/accountsyncdialog.h"
#include "app/badgedtoolbutton.h"
#include "app/conflictdialog.h"
#include "app/settingsdialog.h"
#include "app/upgradedialog.h"
#include "update/updateservice.h"
#include "connectionmanager/connectiondialog.h"
#include "connectionmanager/detailpanel.h"
#include "connectionmanager/grouppanel.h"
#include "connectionmanager/hostlistview.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "knowledgebase/kbdocument.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/kbview.h"
#include "messages/messagecenterdialog.h"
#include "messages/messagestore.h"
#include "style/theme.h"
#include "team/teamstore.h"
#include "team/teamview.h"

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
    m_teamView = new TeamView(m_teamStore, m_messageStore, this);
    connect(m_teamView, &TeamView::openMessageCenterRequested, this, &ConnectionManagerView::openMessageCenter);

    // "连接"/"知识库"/"团队"互斥——点哪个，m_mainStack 就切到对应主区内容；
    // "连接"顺带把筛选重置回全部主机(延续原来单一视图时就有的行为)。
    auto *viewGroup = new QButtonGroup(this);
    viewGroup->setExclusive(true);
    auto *connectionsButton = new QToolButton(iconRail);
    connectionsButton->setCheckable(true);
    connectionsButton->setChecked(true);
    connectionsButton->setText(QStringLiteral("⌂"));
    connectionsButton->setToolTip(tr("连接"));
    connectionsButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(connectionsButton);
    connect(connectionsButton, &QToolButton::clicked, this, [this]() {
        m_mainStack->setCurrentIndex(0);
        m_groupPanel->selectFilter(HostFilter{HostFilter::Kind::All, {}});
    });
    railLayout->addWidget(connectionsButton, 0, Qt::AlignHCenter);

    m_kbButton = new BadgedToolButton(iconRail);
    m_kbButton->setCheckable(true);
    // 纯 Unicode 符号占位，不用 emoji——跟"连接"的 ⌂、账号/设置区的 ⇄/✕ 是
    // 同一个约定，真正的图标资产定下来之后再换。
    m_kbButton->setText(QStringLiteral("▤"));
    m_kbButton->setToolTip(tr("知识库"));
    m_kbButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(m_kbButton);
    connect(m_kbButton, &QToolButton::clicked, this, &ConnectionManagerView::switchToKnowledgeBaseView);
    railLayout->addWidget(m_kbButton, 0, Qt::AlignHCenter);

    m_teamButton = new QToolButton(iconRail);
    m_teamButton->setCheckable(true);
    m_teamButton->setText(QStringLiteral("☺"));
    m_teamButton->setToolTip(tr("团队"));
    m_teamButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(m_teamButton);
    connect(m_teamButton, &QToolButton::clicked, this, &ConnectionManagerView::switchToTeamView);
    railLayout->addWidget(m_teamButton, 0, Qt::AlignHCenter);

    railLayout->addStretch(1);

    // ---- 消息/升级/账号/设置(下半部分，弹窗入口) ----
    m_messageButton = new BadgedToolButton(iconRail);
    m_messageButton->setText(QStringLiteral("✉"));
    m_messageButton->setToolTip(tr("消息"));
    m_messageButton->setCursor(Qt::PointingHandCursor);
    connect(m_messageButton, &QToolButton::clicked, this, &ConnectionManagerView::openMessageCenter);
    railLayout->addWidget(m_messageButton, 0, Qt::AlignHCenter);

    m_upgradeButton = new BadgedToolButton(iconRail);
    m_upgradeButton->setText(QStringLiteral("↑"));
    m_upgradeButton->setToolTip(tr("升级"));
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
    m_accountButton->setCursor(Qt::PointingHandCursor);
    connect(m_accountButton, &QToolButton::clicked, this, [this]() {
        auto *dialog = new AccountSyncDialog(m_syncClient, m_store, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    railLayout->addWidget(m_accountButton, 0, Qt::AlignHCenter);

    auto *settingsButton = new QToolButton(iconRail);
    settingsButton->setText(QStringLiteral("⚙"));
    settingsButton->setToolTip(tr("设置"));
    settingsButton->setCursor(Qt::PointingHandCursor);
    connect(settingsButton, &QToolButton::clicked, this, &ConnectionManagerView::openSettingsDialog);
    railLayout->addWidget(settingsButton, 0, Qt::AlignHCenter);

    root->addWidget(iconRail);

    connect(m_syncClient, &SyncClient::loginFinished, this, [this](bool, const QString &) { refreshAccountIcon(); });
    connect(m_syncClient, &SyncClient::logoutFinished, this, [this]() { refreshAccountIcon(); });
    connect(m_syncClient, &SyncClient::syncFinished, this, [this](bool, const QString &) {
        refreshAccountIcon();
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

    // ---- "连接"页：GroupPanel+HostListView+DetailPanel 包成一个 page，跟
    // m_kbView/m_teamView 一起放进 m_mainStack，由 IconRail 的三个按钮切换。
    m_connectionsPage = new QWidget(this);
    auto *connectionsLayout = new QHBoxLayout(m_connectionsPage);
    connectionsLayout->setContentsMargins(0, 0, 0, 0);
    connectionsLayout->setSpacing(0);

    m_groupPanel = new GroupPanel(m_store, m_connectionsPage);
    connect(m_groupPanel, &GroupPanel::filterChanged, this, [this](const HostFilter &filter) {
        m_hostList->setFilter(filter);
    });
    connectionsLayout->addWidget(m_groupPanel);

    // ---- 主机列表 ----
    m_hostList = new HostListView(m_store, m_connectionsPage);
    connect(m_hostList, &HostListView::newConnectionRequested, this, &ConnectionManagerView::handleNewConnection);
    connect(m_hostList, &HostListView::newLocalTerminalRequested, this,
            &ConnectionManagerView::newLocalTerminalRequested);
    connect(m_hostList, &HostListView::selectionChanged, this, &ConnectionManagerView::handleSelectionChanged);
    connect(m_hostList, &HostListView::editRequested, this, &ConnectionManagerView::handleEditRequested);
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

void ConnectionManagerView::refreshAll()
{
    m_groupPanel->reload();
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
    } else {
        m_accountButton->setIcon(QIcon());
        m_accountButton->setText(loggedIn && !initialSource.isEmpty() ? initialSource.left(1).toUpper()
                                                                       : QStringLiteral("?"));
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

void ConnectionManagerView::openUpgradeDialog()
{
    const ReleaseInfo info = UpdateService::instance()->available();
    if (!info.isValid()) {
        // 从消息中心点进来、但此刻并没有已知的新版本：去查一次，结果由
        // availabilityChanged 驱动左栏图标，用户点图标再看。
        UpdateService::instance()->checkNow(true);
        return;
    }
    auto *dialog = new UpgradeDialog(info, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &UpgradeDialog::skipRequested, UpdateService::instance(), &UpdateService::setSkippedVersion);
    dialog->show();
}

void ConnectionManagerView::openSettingsDialog()
{
    auto *dialog = new SettingsDialog(m_store, m_credentials, m_syncClient, m_trustStore, m_kbStore, m_teamStore, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
}
