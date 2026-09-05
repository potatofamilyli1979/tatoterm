#include "connectionmanager/connectionmanagerview.h"

#include <QButtonGroup>
#include <QFont>
#include <QHBoxLayout>
#include <QPainter>
#include <QPaintEvent>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "app/accountsyncdialog.h"
#include "connectionmanager/connectiondialog.h"
#include "connectionmanager/detailpanel.h"
#include "connectionmanager/grouppanel.h"
#include "connectionmanager/hostlistview.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/kbview.h"
#include "style/theme.h"

namespace
{
// 图标栏账号按钮专用：在基类画完之后叠画右上角待同步条数角标(14x14 的
// accent 方块 + 9px mono 数字)，为 0 时不画。约定见
// design/TatoTerm_知识库/design/qt/readme.md 的"图标栏角标"条目。
class BadgedToolButton : public QToolButton
{
public:
    using QToolButton::QToolButton;

    void setBadgeCount(int count)
    {
        m_badgeCount = count;
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QToolButton::paintEvent(event);
        if (m_badgeCount <= 0)
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF badgeRect(width() - 14, 0, 14, 14);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme::accent());
        painter.drawRect(badgeRect);
        painter.setPen(QColor(0xf2, 0xf2, 0xf3));
        QFont font(QStringLiteral("IBM Plex Mono"), 9);
        painter.setFont(font);
        painter.drawText(badgeRect, Qt::AlignCenter, QString::number(qMin(m_badgeCount, 99)));
    }

private:
    int m_badgeCount = 0;
};
} // namespace

ConnectionManagerView::ConnectionManagerView(ProfileStore *store, CredentialStore *credentials,
                                             SyncClient *syncClient, KbDocumentStore *kbStore, QWidget *parent)
    : QWidget(parent), m_store(store), m_credentials(credentials), m_syncClient(syncClient), m_kbStore(kbStore)
{
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 图标栏 ----
    // "最近 7 天"/"收藏"已经是 GroupPanel 自己的两行(点了同样能筛选)，
    // 图标栏上再放两个功能重复的按钮没有意义，这里不做——设计稿里这两个
    // 位置的方案不采用。上半部分是"连接"/"知识库"两个互斥的主区视图切换；
    // 下半部分是"账号/设置"两个弹窗入口。尺寸/hover/checked 底色都交给
    // assets/qss 里的 #IconRail 规则。
    auto *iconRail = new QWidget(this);
    iconRail->setFixedWidth(theme::kIconRailWidth);
    iconRail->setAttribute(Qt::WA_StyledBackground, true);
    iconRail->setObjectName(QStringLiteral("IconRail"));
    auto *railLayout = new QVBoxLayout(iconRail);
    railLayout->setContentsMargins(0, theme::kSpace3, 0, theme::kSpace3);
    railLayout->setSpacing(theme::kSpace1);

    auto placeholderIcon = [iconRail, railLayout](const QString &tooltip) {
        auto *placeholder = new QWidget(iconRail);
        placeholder->setFixedSize(38, 38);
        placeholder->setAttribute(Qt::WA_StyledBackground, true);
        placeholder->setObjectName(QStringLiteral("connectionManagerIconPlaceholder"));
        placeholder->setToolTip(tooltip);
        theme::styleDynamic(placeholder, [placeholder]() {
            placeholder->setStyleSheet(
                QStringLiteral("#connectionManagerIconPlaceholder { border: 1px dashed %1; }")
                    .arg(theme::cssRgba(theme::dividerColor())));
        });
        railLayout->addWidget(placeholder, 0, Qt::AlignHCenter);
    };

    m_kbView = new KbView(m_kbStore, this);

    // "连接"/"知识库"互斥——点哪个，m_mainStack 就切到对应主区内容；"连接"
    // 顺带把筛选重置回全部主机(延续原来单一视图时就有的行为)。
    auto *viewGroup = new QButtonGroup(this);
    viewGroup->setExclusive(true);
    auto *connectionsButton = new QToolButton(iconRail);
    connectionsButton->setCheckable(true);
    connectionsButton->setChecked(true);
    connectionsButton->setText(QStringLiteral("⌂"));
    connectionsButton->setToolTip(QStringLiteral("连接"));
    connectionsButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(connectionsButton);
    connect(connectionsButton, &QToolButton::clicked, this, [this]() {
        m_mainStack->setCurrentIndex(0);
        m_groupPanel->selectFilter(HostFilter{HostFilter::Kind::All, {}});
    });
    railLayout->addWidget(connectionsButton, 0, Qt::AlignHCenter);

    m_kbButton = new QToolButton(iconRail);
    m_kbButton->setCheckable(true);
    // 纯 Unicode 符号占位，不用 emoji——跟"连接"的 ⌂、账号/设置区的 ⇄/✕ 是
    // 同一个约定，真正的图标资产定下来之后再换。
    m_kbButton->setText(QStringLiteral("▤"));
    m_kbButton->setToolTip(QStringLiteral("知识库"));
    m_kbButton->setCursor(Qt::PointingHandCursor);
    viewGroup->addButton(m_kbButton);
    connect(m_kbButton, &QToolButton::clicked, this, &ConnectionManagerView::switchToKnowledgeBaseView);
    railLayout->addWidget(m_kbButton, 0, Qt::AlignHCenter);

    railLayout->addStretch(1);

    // ---- 账号/设置(下半部分，弹窗入口) ----
    m_accountButton = new BadgedToolButton(iconRail);
    m_accountButton->setCursor(Qt::PointingHandCursor);
    connect(m_accountButton, &QToolButton::clicked, this, [this]() {
        auto *dialog = new AccountSyncDialog(m_syncClient, m_store, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    railLayout->addWidget(m_accountButton, 0, Qt::AlignHCenter);

    placeholderIcon(QStringLiteral("设置(即将上线)"));

    root->addWidget(iconRail);

    connect(m_syncClient, &SyncClient::loginFinished, this, [this](bool, const QString &) { refreshAccountIcon(); });
    connect(m_syncClient, &SyncClient::logoutFinished, this, [this]() { refreshAccountIcon(); });
    connect(m_syncClient, &SyncClient::syncFinished, this, [this](bool, const QString &) { refreshAccountIcon(); });
    connect(m_syncClient, &SyncClient::profileUpdated, this, [this]() { refreshAccountIcon(); });
    refreshAccountIcon();

    // ---- "连接"页：GroupPanel+HostListView+DetailPanel 包成一个 page，跟
    // m_kbView 一起放进 m_mainStack，由 IconRail 的"连接"/"知识库"按钮切换。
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
    root->addWidget(m_mainStack, 1);

    connect(m_kbStore, &KbDocumentStore::documentsChanged, m_kbView, &KbView::refresh);
}

void ConnectionManagerView::switchToKnowledgeBaseView()
{
    m_mainStack->setCurrentIndex(1);
    m_kbButton->setChecked(true);
    m_kbView->refresh();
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

void ConnectionManagerView::refreshAccountIcon()
{
    const bool loggedIn = m_syncClient->isLoggedIn();
    const QString email = m_syncClient->currentEmail();
    const QString nickname = m_syncClient->currentNickname();
    const QString initialSource = nickname.isEmpty() ? email : nickname;
    m_accountButton->setText(loggedIn && !initialSource.isEmpty() ? initialSource.left(1).toUpper()
                                                                   : QStringLiteral("?"));
    m_accountButton->setToolTip(loggedIn ? QStringLiteral("账号与同步 · %1").arg(nickname.isEmpty() ? email : nickname)
                                          : QStringLiteral("账号与同步(未登录)"));

    int pending = 0;
    if (loggedIn) {
        const qint64 since = m_syncClient->lastSyncedAt();
        pending = m_store->groupsChangedSince(since).size() + m_store->profilesChangedSince(since).size() +
            m_store->tagsChangedSince(since).size();
    }
    static_cast<BadgedToolButton *>(m_accountButton)->setBadgeCount(pending);
}
