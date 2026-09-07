#include "app/settingsdialog.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "app/settingsaboutpage.h"
#include "app/settingsaccountpage.h"
#include "app/settingsappearancepage.h"
#include "app/settingsgeneralpage.h"
#include "app/settingsremotedesktoppage.h"
#include "app/settingssecuritypage.h"
#include "app/settingsshortcutspage.h"
#include "app/settingsterminalpage.h"
#include "style/theme.h"

namespace
{
constexpr int kDialogWidth = 960;
constexpr int kDialogHeight = 660;
constexpr int kNavWidth = 194;
constexpr int kNavRowHeight = 30;
} // namespace

SettingsDialog::SettingsDialog(ProfileStore *store, CredentialStore *credentials, SyncClient *syncClient,
                                TrustStore *trustStore, KbDocumentStore *kbStore, TeamStore *teamStore,
                                QWidget *parent)
    : FramelessDialog(parent)
{
    setWindowTitle(QStringLiteral("设置"));
    // 960×660 是设计稿定的"卡片"可见尺寸；FramelessDialog 的阴影靠外层
    // QVBoxLayout 的 kWindowShadowMargin 四周留白实现(不是画在卡片本身上，
    // 见 framelessdialog.cpp 的注释)，所以最终 setFixedSize 要把这圈留白也
    // 算进去，卡片本身仍然精确是 960×660。
    setFixedSize(kDialogWidth + 2 * theme::kWindowShadowMargin, kDialogHeight + 2 * theme::kWindowShadowMargin);

    auto *root = bodyLayout();
    auto *splitRow = new QWidget(this);
    auto *splitLayout = new QHBoxLayout(splitRow);
    splitLayout->setContentsMargins(0, 0, 0, 0);
    splitLayout->setSpacing(0);
    root->addWidget(splitRow, 1);

    // ── 左侧导航 ──
    auto *navPanel = new QWidget(splitRow);
    navPanel->setAttribute(Qt::WA_StyledBackground, true);
    navPanel->setObjectName(QStringLiteral("SettingsNav"));
    navPanel->setFixedWidth(kNavWidth);
    auto *navLayout = new QVBoxLayout(navPanel);
    navLayout->setContentsMargins(0, theme::kSpace3(), 0, theme::kSpace3());
    navLayout->setSpacing(0);

    static const QStringList kPageNames = {
        QStringLiteral("通用"),      QStringLiteral("外观"),         QStringLiteral("终端"),
        QStringLiteral("远程桌面"),  QStringLiteral("快捷键"),       QStringLiteral("账号与同步"),
        QStringLiteral("安全与密钥链"), QStringLiteral("关于"),
    };

    m_nav = new QListWidget(navPanel);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setFixedHeight(kNavRowHeight * kPageNames.size());
    for (const QString &name : kPageNames)
        m_nav->addItem(name);
    navLayout->addWidget(m_nav);
    navLayout->addStretch(1);

    auto *searchWrap = new QWidget(navPanel);
    auto *searchWrapLayout = new QVBoxLayout(searchWrap);
    searchWrapLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    m_search = new QLineEdit(searchWrap);
    m_search->setPlaceholderText(QStringLiteral("搜索设置"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsDialog::handleSearchTextChanged);
    searchWrapLayout->addWidget(m_search);
    navLayout->addWidget(searchWrap);

    splitLayout->addWidget(navPanel);

    // ── 右侧内容 ──
    m_stack = new QStackedWidget(splitRow);
    m_stack->setAttribute(Qt::WA_StyledBackground, true);
    m_stack->setObjectName(QStringLiteral("SettingsPane"));
    m_stack->addWidget(new SettingsGeneralPage(m_stack));
    m_stack->addWidget(new SettingsAppearancePage(m_stack));
    m_stack->addWidget(new SettingsTerminalPage(m_stack));
    m_stack->addWidget(new SettingsRemoteDesktopPage(m_stack));
    m_stack->addWidget(new SettingsShortcutsPage(m_stack));
    m_stack->addWidget(new SettingsAccountPage(syncClient, store, kbStore, teamStore, m_stack));
    m_stack->addWidget(new SettingsSecurityPage(trustStore, store, credentials, m_stack));
    m_stack->addWidget(new SettingsAboutPage(m_stack));
    splitLayout->addWidget(m_stack, 1);

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            m_stack->setCurrentIndex(row);
    });
    m_nav->setCurrentRow(0);
}

void SettingsDialog::handleSearchTextChanged(const QString &text)
{
    // 简化版搜索——只按分页名称做大小写不敏感的子串过滤，隐藏不匹配的导航
    // 行；不做"跳转到具体某一行并高亮"那套(Phase 6d 计划明确把这个挪到
    // 后续)。命中项为空时不强行清空选中状态，用户清空搜索框后所有行都会
    // 重新出现。
    const QString needle = text.trimmed();
    for (int i = 0; i < m_nav->count(); ++i) {
        QListWidgetItem *item = m_nav->item(i);
        const bool matches = needle.isEmpty() || item->text().contains(needle, Qt::CaseInsensitive);
        item->setHidden(!matches);
    }
}
