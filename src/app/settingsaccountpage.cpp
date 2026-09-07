#include "app/settingsaccountpage.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include "app/accountsyncpanel.h"
#include "app/settingsswitch.h"
#include "app/settingswidgets.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/theme.h"
#include "team/teamstore.h"

SettingsAccountPage::SettingsAccountPage(SyncClient *syncClient, ProfileStore *store, KbDocumentStore *kbStore,
                                          TeamStore *teamStore, QWidget *parent)
    : QWidget(parent), m_syncClient(syncClient), m_store(store), m_kbStore(kbStore), m_teamStore(teamStore)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace4());

    // 头像/登录表单/同步统计/立即同步/退出——继续复用现成的 AccountSyncPanel，
    // 见头文件类注释。管理后台入口(Django 自带 /admin/)加在这里，跟现有
    // "在浏览器中注册"是同一个 QDesktopServices::openUrl() 模式。
    auto *panel = new AccountSyncPanel(syncClient, store, this);
    root->addWidget(panel);

    auto *adminButton = new QPushButton(QStringLiteral("管理后台"), this);
    theme::styleButton(adminButton, theme::ButtonVariant::Ghost);
    connect(adminButton, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl(m_syncClient->serverBaseUrl() + QStringLiteral("/admin/")));
    });
    auto *adminRow = new QHBoxLayout();
    adminRow->addStretch(1);
    adminRow->addWidget(adminButton);
    root->addLayout(adminRow);

    // 下面这一整块(同步分类开关 + 冲突处理策略)只在已登录时有意义——未登录
    // 时同步本来就不会发生，见 refreshVisibility()。
    m_syncContentSection = new QWidget(this);
    auto *sectionLayout = new QVBoxLayout(m_syncContentSection);
    sectionLayout->setContentsMargins(0, 0, 0, 0);
    sectionLayout->setSpacing(theme::kSpace4());

    // ── 同步内容(三个真实分类 + 一个恒禁用的"密码与私钥口令") ──
    auto *syncContentLayout = new QVBoxLayout();
    syncContentLayout->setSpacing(theme::kSpace2());
    syncContentLayout->addWidget(settingswidgets::makeSectionHeading(m_syncContentSection, QStringLiteral("同步内容")));
    auto *syncRows = new QVBoxLayout();
    syncRows->setContentsMargins(0, 0, 0, 0);
    syncRows->setSpacing(0);

    auto *connectionsSwitch = new SettingsSwitch(m_syncContentSection);
    connectionsSwitch->setChecked(m_syncClient->categoryEnabled(QStringLiteral("connections")));
    connect(connectionsSwitch, &SettingsSwitch::toggled, this,
            [this](bool checked) { m_syncClient->setCategoryEnabled(QStringLiteral("connections"), checked); });
    m_connectionsCard = settingswidgets::makeSettingsRow(m_syncContentSection, QStringLiteral("连接与分组"), QString(),
                                                          connectionsSwitch);
    syncRows->addWidget(m_connectionsCard);

    auto *kbSwitch = new SettingsSwitch(m_syncContentSection);
    kbSwitch->setChecked(m_syncClient->categoryEnabled(QStringLiteral("kb")));
    connect(kbSwitch, &SettingsSwitch::toggled, this,
            [this](bool checked) { m_syncClient->setCategoryEnabled(QStringLiteral("kb"), checked); });
    m_kbCard = settingswidgets::makeSettingsRow(m_syncContentSection, QStringLiteral("知识库"), QString(), kbSwitch);
    syncRows->addWidget(m_kbCard);

    auto *teamsSwitch = new SettingsSwitch(m_syncContentSection);
    teamsSwitch->setChecked(m_syncClient->categoryEnabled(QStringLiteral("teams")));
    connect(teamsSwitch, &SettingsSwitch::toggled, this,
            [this](bool checked) { m_syncClient->setCategoryEnabled(QStringLiteral("teams"), checked); });
    m_teamsCard =
        settingswidgets::makeSettingsRow(m_syncContentSection, QStringLiteral("团队与消息"), QString(), teamsSwitch);
    syncRows->addWidget(m_teamsCard);

    auto *passwordSwitch = new SettingsSwitch(m_syncContentSection);
    passwordSwitch->setEnabled(false); // 永远不参与同步，见 CredentialStore/密钥链的既有设计
    auto *passwordRow = settingswidgets::makeSettingsRow(m_syncContentSection, QStringLiteral("密码与私钥口令"),
                                                          QStringLiteral("仅本机密钥链，永不上传"), passwordSwitch);
    settingswidgets::markLastRow(passwordRow);
    syncRows->addWidget(passwordRow);

    syncContentLayout->addLayout(syncRows);
    sectionLayout->addLayout(syncContentLayout);

    // ── 冲突处理 3 选 1 ──
    auto *conflictSection = new QVBoxLayout();
    conflictSection->setSpacing(theme::kSpace2());
    conflictSection->addWidget(settingswidgets::makeSectionHeading(m_syncContentSection, QStringLiteral("冲突处理")));
    static const QString kPolicyValues[] = {QStringLiteral("ask"), QStringLiteral("cloud"), QStringLiteral("local")};
    int policyIndex = 0;
    for (int i = 0; i < 3; ++i) {
        if (kPolicyValues[i] == m_syncClient->conflictPolicy())
            policyIndex = i;
    }
    auto *policySeg = settingswidgets::makeSegmented(
        m_syncContentSection,
        {QStringLiteral("每次询问"), QStringLiteral("以云端为准"), QStringLiteral("以本机为准")}, policyIndex,
        [this](int index) { m_syncClient->setConflictPolicy(kPolicyValues[index]); });
    auto *policyRow = settingswidgets::makeSettingsRow(
        m_syncContentSection, QStringLiteral("同步冲突时"),
        QStringLiteral("同步链本身不会暂停，冲突条目会在同步完成后按这里的选择处理"), policySeg);
    settingswidgets::markLastRow(policyRow);
    conflictSection->addWidget(policyRow);
    sectionLayout->addLayout(conflictSection);

    root->addWidget(m_syncContentSection);
    root->addStretch(1);

    refreshCategoryLabels();
    refreshVisibility();
    connect(m_syncClient, &SyncClient::syncFinished, this,
            [this](bool, const QString &) { refreshCategoryLabels(); });
    connect(panel, &AccountSyncPanel::modeChanged, this, &SettingsAccountPage::refreshVisibility);
}

void SettingsAccountPage::refreshCategoryLabels()
{
    // makeSettingsRow() 建的是一整行 QWidget，行内名字那个 QLabel 的
    // objectName 是 "RowName"(见 settingswidgets.cpp)——直接改它的文字带上
    // 真实数量，不去改 makeSettingsRow() 的签名再传一份摘要(那样每次数量
    // 变化还要重新构造整行)。
    if (auto *label = m_connectionsCard->findChild<QLabel *>(QStringLiteral("RowName"))) {
        label->setText(QStringLiteral("连接与分组 · %1 台 · %2 组")
                            .arg(m_store->listProfiles().size())
                            .arg(m_store->listGroups().size()));
    }
    if (m_kbStore) {
        if (auto *label = m_kbCard->findChild<QLabel *>(QStringLiteral("RowName")))
            label->setText(QStringLiteral("知识库 · %1 篇").arg(m_kbStore->listDocuments().size()));
    }
    if (m_teamStore) {
        if (auto *label = m_teamsCard->findChild<QLabel *>(QStringLiteral("RowName")))
            label->setText(QStringLiteral("团队与消息 · %1 个团队").arg(m_teamStore->myTeams().size()));
    }
}

void SettingsAccountPage::refreshVisibility()
{
    m_syncContentSection->setVisible(m_syncClient->isLoggedIn());
}
