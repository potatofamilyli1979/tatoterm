#include "app/settingsaccountpage.h"

#include <QDesktopServices>
#include <QLineEdit>
#include <QMessageBox>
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

    // ── 服务器地址 ──
    // 自托管场景没有官方地址，必须让用户自己填。Phase 6b 当时硬编码在
    // syncclient.cpp 里、把这一项记成已知限制，这里补上。放在登录表单下面
    // 而不是更靠上：绝大多数时候填一次就再也不用动，不该占据首屏。
    auto *serverSection = new QVBoxLayout();
    serverSection->setSpacing(theme::kSpace2());
    serverSection->addWidget(settingswidgets::makeSectionHeading(this, QStringLiteral("服务器")));
    m_serverEdit = new QLineEdit(m_syncClient->serverBaseUrl(), this);
    m_serverEdit->setPlaceholderText(QStringLiteral("http://主机:端口"));
    m_serverEdit->setMinimumWidth(260);
    // 编辑完(回车或失去焦点)才提交，不是每敲一个字符就改一次——改地址会连带
    // 退登录，边打字边触发显然不行。
    connect(m_serverEdit, &QLineEdit::editingFinished, this, &SettingsAccountPage::applyServerUrl);
    auto *serverRow = settingswidgets::makeSettingsRow(
        this, QStringLiteral("服务器地址"),
        QStringLiteral("改动后会退出当前登录——访问令牌由原服务器签发，对新服务器无效"), m_serverEdit);
    settingswidgets::markLastRow(serverRow);
    serverSection->addWidget(serverRow);
    root->addLayout(serverSection);

    // "已同步设备"这张表做在网页账号管理页上，客户端只给一个入口，不在这里
    // 再实现一遍表格 + 撤销确认。理由是这个功能的典型使用场景是"我的笔记本丢
    // 了，用另一台机器/手机把它踢掉"——那台机器上不一定装着客户端，网页才是
    // 真正够得着的地方；客户端里再做一份要维护两套 UI，收益不对等。
    auto *devicesButton = new QPushButton(QStringLiteral("已同步设备"), this);
    theme::styleButton(devicesButton, theme::ButtonVariant::Ghost);
    connect(devicesButton, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl(m_syncClient->serverBaseUrl() + QStringLiteral("/accounts/profile/")));
    });

    auto *adminButton = new QPushButton(QStringLiteral("管理后台"), this);
    theme::styleButton(adminButton, theme::ButtonVariant::Ghost);
    connect(adminButton, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl(m_syncClient->serverBaseUrl() + QStringLiteral("/admin/")));
    });
    auto *adminRow = new QHBoxLayout();
    adminRow->addStretch(1);
    adminRow->addWidget(devicesButton);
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

void SettingsAccountPage::applyServerUrl()
{
    const QString typed = m_serverEdit->text().trimmed();
    const QString before = m_syncClient->serverBaseUrl();
    if (typed == before)
        return;

    // 只做最基本的形态校验:必须带 http/https scheme。不做连通性检查——服务器
    // 临时不可达不代表地址填错了(也不该因此拒绝用户保存)，连不连得上由登录
    // 表单那边已有的 checkServerReachable() 去报。
    if (!typed.isEmpty() && !typed.startsWith(QStringLiteral("http://"))
        && !typed.startsWith(QStringLiteral("https://"))) {
        QMessageBox::warning(this, QStringLiteral("地址格式不对"),
                              QStringLiteral("服务器地址要以 http:// 或 https:// 开头。"));
        m_serverEdit->setText(before);
        return;
    }

    if (m_syncClient->isLoggedIn()) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("更换服务器"),
            QStringLiteral("更换服务器地址会退出当前登录（%1）。\n本地数据不会删除，重新登录后按新服务器的内容同步。\n\n继续吗？")
                .arg(m_syncClient->currentEmail()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            m_serverEdit->setText(before);
            return;
        }
    }

    m_syncClient->setServerBaseUrl(typed);
    m_serverEdit->setText(m_syncClient->serverBaseUrl()); // 回填归一化之后的值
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
