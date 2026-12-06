#include "app/settingsdialog.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "app/settingsaboutpage.h"
#include "app/settingsaipage.h"
#include "app/settingsaccountpage.h"
#include "app/settingsappearancepage.h"
#include "app/settingsgeneralpage.h"
#include "app/settingsremotedesktoppage.h"
#include "app/settingssecuritypage.h"
#include "app/settingsshortcutspage.h"
#include "app/settingsterminalpage.h"
#include "app/settingswidgets.h"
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
    setWindowTitle(tr("设置"));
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
        tr("通用"),      tr("外观"),         tr("终端"),
        tr("AI 助手"),   tr("远程桌面"),     tr("快捷键"),
        tr("账号与同步"), tr("安全与密钥链"), tr("关于"),
    };

    m_nav = new QListWidget(navPanel);
    m_nav->setAccessibleName(tr("设置分类"));
    m_nav->setObjectName(QStringLiteral("SettingsNavList")); // 测试用它切页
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
    m_search->setPlaceholderText(tr("搜索设置"));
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
    // 每一页各自套一层滚动区：正文区只有 621px 高，而远程桌面那一页最小也要
    // 720px，通用页 648px（各页数字见 settingswidgets::wrapScrollablePage 的
    // 注释）。不套的话 QStackedWidget 会把页面硬压到 621，行距和说明文字全被挤
    // 在一起。
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsGeneralPage(), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsAppearancePage(), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsTerminalPage(), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsAiPage(credentials, m_stack), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsRemoteDesktopPage(), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsShortcutsPage(), m_stack));
    m_stack->addWidget(
        settingswidgets::wrapScrollablePage(new SettingsAccountPage(syncClient, store, kbStore, teamStore), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(
        new SettingsSecurityPage(trustStore, store, credentials, syncClient), m_stack));
    m_stack->addWidget(settingswidgets::wrapScrollablePage(new SettingsAboutPage(), m_stack));
    splitLayout->addWidget(m_stack, 1);

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0)
            return;
        m_stack->setCurrentIndex(row);
        // 滚动位置回到顶部：各页共用同一个位置，上一页滚到中间再切到下一页，
        // 用户会以为"这一页开头少了东西"。
        if (auto *area = scrollAreaOfCurrentPage())
            area->verticalScrollBar()->setValue(0);
    });
    m_nav->setCurrentRow(0);
}

QScrollArea *SettingsDialog::scrollAreaOfCurrentPage() const
{
    return qobject_cast<QScrollArea *>(m_stack->currentWidget());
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
        auto *item = new QListWidgetItem(tr("没有匹配的设置"), m_results);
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

    // 命中可能在折叠线以下（远程桌面页就装不下整页）——搜索本来就是"不用手翻"
    // 的意思，所以顺手滚到它。延迟一轮事件循环再滚：刚 setCurrentIndex 时这一页
    // 还没排过布局，几何位置是旧的，ensureWidgetVisible 会滚到错误的位置。
    if (auto *area = scrollAreaOfCurrentPage()) {
        QPointer<QWidget> target = hit.target;
        QTimer::singleShot(0, area, [area, target]() {
            if (target != nullptr)
                area->ensureWidgetVisible(target);
            else
                area->verticalScrollBar()->setValue(0);
        });
    }
}

void SettingsDialog::selectPage(const QString &name)
{
    const int index = m_pageNames.indexOf(name);
    if (index < 0)
        return;
    // 搜索状态下结果列表盖着导航，先把搜索清掉再切页。
    m_search->clear();
    m_nav->setCurrentRow(index);
    m_stack->setCurrentIndex(index);
}
