#include "app/settingsdialog.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QStackedWidget>
#include <QTableWidget>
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

    m_pageNames = {
        QStringLiteral("通用"),      QStringLiteral("外观"),         QStringLiteral("终端"),
        QStringLiteral("远程桌面"),  QStringLiteral("快捷键"),       QStringLiteral("账号与同步"),
        QStringLiteral("安全与密钥链"), QStringLiteral("关于"),
    };

    m_nav = new QListWidget(navPanel);
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setFixedHeight(kNavRowHeight * m_pageNames.size());
    for (const QString &name : m_pageNames)
        m_nav->addItem(name);
    navLayout->addWidget(m_nav);
    // 结果列表跟导航列表占同一个位置，搜索时二者互换。它也在 #SettingsNav
    // 里，行高/悬停/选中色直接继承导航那几条 qss，不用另写。
    m_results = new QListWidget(navPanel);
    m_results->setFrameShape(QFrame::NoFrame);
    m_results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_results->setTextElideMode(Qt::ElideRight);
    m_results->hide();
    connect(m_results, &QListWidget::currentRowChanged, this, &SettingsDialog::jumpToHit);
    navLayout->addWidget(m_results, 10);
    navLayout->addStretch(1);

    auto *searchWrap = new QWidget(navPanel);
    auto *searchWrapLayout = new QVBoxLayout(searchWrap);
    searchWrapLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    m_search = new QLineEdit(searchWrap);
    m_search->setPlaceholderText(QStringLiteral("搜索设置"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsDialog::handleSearchTextChanged);
    // 回车跳到下一条结果（循环），不用把手从键盘上挪开。
    connect(m_search, &QLineEdit::returnPressed, this, [this]() {
        if (m_hits.isEmpty())
            return;
        m_results->setCurrentRow((m_results->currentRow() + 1) % m_hits.size());
    });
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
    clearHighlights();
    const QString needle = text.trimmed();
    if (needle.isEmpty()) {
        // 退出搜索：换回导航列表，停在当前这一页（刚才跳到哪就在哪，别弹回去）
        m_hits.clear();
        m_results->clear();
        m_results->hide();
        m_nav->show();
        return;
    }

    m_hits = settingssearch::search(m_stack, m_pageNames, needle);
    m_results->blockSignals(true);
    m_results->clear();
    for (const SettingsSearchHit &hit : m_hits) {
        const QString label = hit.target == nullptr ? hit.pageName
                                                    : QStringLiteral("%1 › %2").arg(hit.pageName, hit.title);
        auto *item = new QListWidgetItem(label, m_results);
        item->setToolTip(label);
    }
    if (m_hits.isEmpty()) {
        auto *item = new QListWidgetItem(QStringLiteral("没有匹配的设置"), m_results);
        item->setFlags(Qt::NoItemFlags);
    }
    m_results->blockSignals(false);
    m_nav->hide();
    m_results->show();
    // 自动跳到第一条：边敲字边能看到命中在哪，不用每次都去点。焦点留在搜索框。
    if (!m_hits.isEmpty())
        m_results->setCurrentRow(0);
}

void SettingsDialog::clearHighlights()
{
    for (const QPointer<QWidget> &w : m_highlighted) {
        if (w != nullptr)
            settingssearch::setHighlighted(w, false);
    }
    m_highlighted.clear();
}

void SettingsDialog::jumpToHit(int index)
{
    if (index < 0 || index >= m_hits.size())
        return;
    const SettingsSearchHit &hit = m_hits.at(index);
    m_stack->setCurrentIndex(hit.pageIndex);
    // 导航列表此刻藏着，但退出搜索时要停在这一页——静默同步它的选中行
    m_nav->blockSignals(true);
    m_nav->setCurrentRow(hit.pageIndex);
    m_nav->blockSignals(false);

    // 高亮**这一页上所有**命中，不只是选中的那条：一页里命中好几处时，用户
    // 一眼就能看全，不用在结果列表里一条条点。
    clearHighlights();
    for (const SettingsSearchHit &h : m_hits) {
        if (h.pageIndex != hit.pageIndex || h.target == nullptr || h.tableRow >= 0)
            continue;
        settingssearch::setHighlighted(h.target, true);
        m_highlighted.append(h.target);
    }
    // 快捷键表的命中是"某一行"，用表格自己的选中和滚动来表达
    if (hit.tableRow >= 0) {
        if (auto *table = qobject_cast<QTableWidget *>(hit.target.data())) {
            table->selectRow(hit.tableRow);
            table->scrollToItem(table->item(hit.tableRow, 0));
        }
    }
}
