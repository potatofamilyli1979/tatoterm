#include "connectionmanager/hostlistview.h"

#include <QButtonGroup>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "connectionmanager/searchquery.h"
#include "core/profilestore.h"
#include "core/localshell.h"
#include "style/theme.h"

namespace
{
QString formatRelativeTime(qint64 epochSecs)
{
    if (epochSecs <= 0)
        return QCoreApplication::translate("HostListView", "从未");
    const qint64 diff = QDateTime::currentSecsSinceEpoch() - epochSecs;
    if (diff < 60)
        return QCoreApplication::translate("HostListView", "刚刚");
    if (diff < 3600)
        return QCoreApplication::translate("HostListView", "%1 分钟").arg(diff / 60);
    if (diff < 86400)
        return QCoreApplication::translate("HostListView", "%1 小时").arg(diff / 3600);
    if (diff < 86400 * 2)
        return QCoreApplication::translate("HostListView", "昨天");
    if (diff < 86400 * 7)
        return QCoreApplication::translate("HostListView", "%1 天").arg(diff / 86400);
    return QDateTime::fromSecsSinceEpoch(epochSecs).toString(QStringLiteral("MM-dd"));
}

// Qt 判断"当前悬停"是按单个 item(cell)算的(QStyleOptionViewItem::state
// 里的 State_MouseOver 只在鼠标正下方那一格为真)，QSS 的 ::item:hover
// 没法用来实现"整行一起高亮"这种效果——自己维护"当前悬停在哪一行"
// (HostListView 通过 QTableWidget::entered 信号 + viewport 的 Leave 事件
// 更新，见构造函数)，delegate 里按行号判断要不要画高亮，不依赖 Qt 自己
// 那套按 cell 算的悬停状态。
class HoverRowDelegate : public QStyledItemDelegate
{
public:
    explicit HoverRowDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}

    void setHoverRow(int row) { m_hoverRow = row; }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        // 悬停高亮的优先级比选中态低——选中的行已经有 accent 底色了，
        // 不需要再叠一层，叠了反而会让选中行看起来颜色不对。
        if (index.row() == m_hoverRow && !(opt.state & QStyle::State_Selected))
            painter->fillRect(opt.rect, theme::textAlpha(4));
        QStyledItemDelegate::paint(painter, opt, index);
    }

private:
    int m_hoverRow = -1;
};

QString formatAddress(const ConnectionProfile &p)
{
    // 本地会话没有"地址"可显示，这一格放实际会启动的 shell。取值跟
    // LocalTerminalSession 用的是同一个来源(core/localshell.h)——以前这里自己
    // 拼了个 "/bin/" + $SHELL 的短名，在 Windows 上既没有 /bin 也没有 $SHELL。
    if (p.protocol == ConnectionProtocol::Local)
        return localshell::path();
    QString addr = p.host;
    if (p.port != 0)
        addr += QStringLiteral(":") + QString::number(p.port);
    return addr;
}
} // namespace

HostListView::HostListView(ProfileStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // 这里不画 border-bottom——下面表格的表头自己有一条(QHeaderView::section
    // 的 QSS)，工具栏和表头贴得很近，两条线挤在一起反而显得多余，只留
    // 表头那一条就够把"筛选/操作区"和"数据区"分开了。
    auto *toolbar = new QWidget(this);
    auto *toolbarLayout = new QVBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    toolbarLayout->setSpacing(theme::kSpace2());

    auto *searchRow = new QHBoxLayout();
    m_search = new QLineEdit(toolbar);
    m_search->setPlaceholderText(tr("搜索名称 / 地址 / 标签，或 group:xxx proto:ssh"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, &HostListView::applyFilters);
    searchRow->addWidget(m_search, 1);

    auto *newConnectionButton = new QPushButton(tr("+ 新建连接"), toolbar);
    theme::styleButton(newConnectionButton, theme::ButtonVariant::Primary);
    connect(newConnectionButton, &QPushButton::clicked, this, &HostListView::newConnectionRequested);
    searchRow->addWidget(newConnectionButton);

    auto *localTerminalButton = new QPushButton(tr("本地终端"), toolbar);
    theme::styleButton(localTerminalButton, theme::ButtonVariant::Secondary);
    connect(localTerminalButton, &QPushButton::clicked, this, &HostListView::newLocalTerminalRequested);
    searchRow->addWidget(localTerminalButton);

    toolbarLayout->addLayout(searchRow);

    auto *hitRow = new QHBoxLayout();
    m_hitCountLabel = new QLabel(toolbar);
    theme::styleDynamic(m_hitCountLabel, [this]() {
        m_hitCountLabel->setStyleSheet(
            QStringLiteral("font: 11px 'IBM Plex Mono'; letter-spacing: 1px; color: %1;")
                .arg(theme::cssRgba(theme::textAlpha(55))));
    });
    hitRow->addWidget(m_hitCountLabel);
    hitRow->addStretch(1);

    // 排序切换——对应设计稿"最近使用/名称"分段控件。容器 objectName 设成
    // Segmented、按钮用 QToolButton，对应 assets/qss/tatoterm-light.qss 的
    // #Segmented/#Segmented QToolButton 规则(那条规则是按 QToolButton 类型
    // 选择器写的，QPushButton 不会命中，所以这里从 QPushButton 换成
    // QToolButton，不是随手选的类型)。
    auto *sortSeg = new QWidget(toolbar);
    sortSeg->setAttribute(Qt::WA_StyledBackground, true);
    sortSeg->setObjectName(QStringLiteral("Segmented"));
    auto *sortSegLayout = new QHBoxLayout(sortSeg);
    sortSegLayout->setContentsMargins(0, 0, 0, 0);
    sortSegLayout->setSpacing(0);
    auto *sortGroup = new QButtonGroup(sortSeg);
    sortGroup->setExclusive(true);
    m_sortRecentButton = new QToolButton(sortSeg);
    m_sortRecentButton->setText(tr("最近使用"));
    m_sortNameButton = new QToolButton(sortSeg);
    m_sortNameButton->setText(tr("名称"));
    for (QToolButton *btn : {m_sortRecentButton, m_sortNameButton}) {
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        sortGroup->addButton(btn);
        sortSegLayout->addWidget(btn);
    }
    m_sortRecentButton->setChecked(true);
    connect(m_sortRecentButton, &QPushButton::clicked, this, [this]() { setSortMode(SortMode::Recent); });
    connect(m_sortNameButton, &QPushButton::clicked, this, [this]() { setSortMode(SortMode::Name); });
    hitRow->addWidget(sortSeg);
    toolbarLayout->addLayout(hitRow);

    outer->addWidget(toolbar);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels(
        {tr("名称"), tr("协议"), tr("地址"), tr("分组"),
         tr("状态")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->setColumnWidth(1, 64);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    m_table->setColumnWidth(4, 80);
    // 设计稿(.table th { text-align: left })里表头全部左对齐，只有最后
    // "状态"这一列单独右对齐——QSS 的 QHeaderView::section 选择器不支持
    // 按列区分，对齐方式只能在代码里逐列设置。默认高度是 Qt 按字体+一圈
    // 内部 margin 自动算的，比设计稿的观感明显偏高，固定成一个矮一点的值。
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setFixedHeight(28);
    if (QTableWidgetItem *statusHeader = m_table->horizontalHeaderItem(4))
        statusHeader->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(30);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setShowGrid(false);
    m_table->setAlternatingRowColors(false);
    m_table->setFocusPolicy(Qt::StrongFocus);
    // 悬停高亮要靠 mouse move 事件实时更新 :hover 伪状态——Qt 默认不追踪
    // 没按键的鼠标移动，不开 mouseTracking 的话只有点下去那一下才会更新，
    // 悬停效果等于没有(用户反馈过这一点：左侧分组列表能看到悬停效果，
    // 这边不行，就是这个原因，FilterRow 自己已经 setMouseTracking(true)
    // 了，见 filterrow.cpp)。手型指针也是同一批"这是可点的东西"的视觉
    // 提示，一起补上。
    m_table->setMouseTracking(true);
    m_table->setCursor(Qt::PointingHandCursor);
    // 表格/表头/选中行样式交给 assets/qss/tatoterm-light.qss 的 #HostTable
    // /QHeaderView::section 规则(选中行底色定成了 accent-100 纯色
    // #eef6ff，见 theme::accent100())。QPalette 这份沿用之前踩坑时留的
    // 冗余兜底(见旧注释：GNOME 下曾经怀疑过"GTK 集成绘制绕过 item 级 QSS"，
    // 后来查实是 cssRgba() 的 alpha 浮点数/整数格式问题，QSS 早就修好了，
    // 但两处都设更保险)，颜色跟着新版一起换成 accent100，不留旧的 alpha-36
    // 近似值。
    // 没有 QTableWidget::item:hover 规则(新 QSS 里也没有)——Qt 算"当前
    // 悬停"是按单个 item(cell)算的，QSS 的 :hover 伪状态只能高亮鼠标正下方
    // 那一格，做不出整行一起亮的效果，见下面 HoverRowDelegate 手绘整行高亮。
    m_table->setObjectName(QStringLiteral("HostTable"));

    // HighlightedText 用的 theme::text()，深浅色变化时要重新设一遍(见
    // theme::styleDynamic() 的注释)——QPalette 跟 setStyleSheet() 一样，
    // 一次 setPalette() 之后不会自己跟着 theme:: 函数的返回值变化。
    theme::styleDynamic(m_table, [this]() {
        QPalette tablePalette = m_table->palette();
        tablePalette.setColor(QPalette::Active, QPalette::Highlight, theme::accent100());
        tablePalette.setColor(QPalette::Active, QPalette::HighlightedText, theme::text());
        tablePalette.setColor(QPalette::Inactive, QPalette::Highlight, theme::accent100());
        tablePalette.setColor(QPalette::Inactive, QPalette::HighlightedText, theme::text());
        m_table->setPalette(tablePalette);
    });

    connect(m_table, &QTableWidget::itemSelectionChanged, this, &HostListView::selectionChanged);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_visibleProfiles.size())
            emit connectRequested(m_visibleProfiles[row].id);
    });
    // Enter/Return 连接选中主机——见 eventFilter() 的注释。
    m_table->installEventFilter(this);

    // 整行悬停高亮——见 HoverRowDelegate 的注释。entered(QModelIndex) 在
    // mouseTracking 开着的前提下，鼠标移到一个新 index 时触发，正好拿来
    // 更新"当前悬停在哪一行"；鼠标移出整个表格区域时不会有对应的
    // "leave" index，装个事件过滤器盯 viewport 的 Leave 事件来清空，
    // 不然鼠标移开之后最后悬停的那一行会一直亮着。
    auto *hoverDelegate = new HoverRowDelegate(this);
    m_table->setItemDelegate(hoverDelegate);
    m_hoverDelegate = hoverDelegate;
    connect(m_table, &QTableWidget::entered, this, [this, hoverDelegate](const QModelIndex &index) {
        hoverDelegate->setHoverRow(index.row());
        m_table->viewport()->update();
    });
    m_table->viewport()->installEventFilter(this);

    outer->addWidget(m_table, 1);

    // 背景/边框/字体交给 assets/qss/tatoterm-light.qss 的 #StatusBar 规则
    // (跟 app/sessionstatusbar.cpp 的窗口级状态栏共用同一个 objectName——
    // 两处视觉语言本来就是同一套，QSS 规则重复命中不是 bug)，hint 这个
    // QLabel 不再单独设字体/颜色，靠 QSS 从 #StatusBar 继承下来。
    auto *statusBar = new QWidget(this);
    statusBar->setFixedHeight(theme::kStatusBarHeight);
    statusBar->setAttribute(Qt::WA_StyledBackground, true);
    statusBar->setObjectName(QStringLiteral("StatusBar"));
    auto *statusLayout = new QHBoxLayout(statusBar);
    statusLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    auto *hint = new QLabel(tr("双击 / 回车连接"), statusBar);
    statusLayout->addWidget(hint);
    statusLayout->addStretch(1);
    outer->addWidget(statusBar);

    applyFilters();
}

void HostListView::reload()
{
    applyFilters();
}

void HostListView::setFilter(const HostFilter &filter)
{
    m_filter = filter;
    applyFilters();
}

void HostListView::setConnectedProfileIds(const QSet<qint64> &ids)
{
    m_connectedIds = ids;
    // 这个方法不改 m_visibleProfiles，只是刷新"已连接"这一列的显示，所以
    // 这里可以直接读 currentRow() 索引进当前的 m_visibleProfiles(还没被
    // 改动过，索引仍然有效)，不用像 applyFilters() 那样在改列表内容之前
    // 先记一份。
    qint64 currentId = 0;
    const int currentRow = m_table->currentRow();
    if (currentRow >= 0 && currentRow < m_visibleProfiles.size())
        currentId = m_visibleProfiles[currentRow].id;
    rebuildTable(currentId);
}

std::optional<ConnectionProfile> HostListView::selectedProfile() const
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_visibleProfiles.size())
        return std::nullopt;
    return m_visibleProfiles[row];
}

bool HostListView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_table && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            const int row = m_table->currentRow();
            if (row >= 0 && row < m_visibleProfiles.size()) {
                emit connectRequested(m_visibleProfiles[row].id);
                return true;
            }
        }
    }
    if (watched == m_table->viewport() && event->type() == QEvent::Leave) {
        static_cast<HoverRowDelegate *>(m_hoverDelegate)->setHoverRow(-1);
        m_table->viewport()->update();
    }
    return QWidget::eventFilter(watched, event);
}

void HostListView::setSortMode(SortMode mode)
{
    if (m_sortMode == mode)
        return;
    m_sortMode = mode;
    applyFilters();
}

void HostListView::applyFilters()
{
    // 在改动 m_visibleProfiles 之前，先把"现在选中的是哪条 profile"记成
    // id——不能等进了 rebuildTable() 再读，那时候 m_visibleProfiles 已经是
    // 筛选之后的新列表了，用旧的行号去索引新列表会读到完全不相关的那条
    // (或者越界)。
    qint64 previouslySelectedId = 0;
    const int previousRow = m_table->currentRow();
    if (previousRow >= 0 && previousRow < m_visibleProfiles.size())
        previouslySelectedId = m_visibleProfiles[previousRow].id;

    const QVector<ConnectionProfile> all = m_store->listProfiles();
    const SearchQuery query = parseSearchQuery(m_search->text());

    QHash<qint64, QString> groupNames;
    for (const ConnectionGroup &g : m_store->listGroups())
        groupNames.insert(g.id, g.name);

    m_visibleProfiles.clear();
    for (const ConnectionProfile &p : all) {
        bool matches = true;
        switch (m_filter.kind) {
        case HostFilter::Kind::All:
            matches = true;
            break;
        case HostFilter::Kind::Favorite:
            matches = p.favorite;
            break;
        case HostFilter::Kind::Recent:
            // 跟 GroupPanel::rebuildRows() 里"最近 7 天"计数用的同一个阈值，
            // 两边各写一份判断只是为了不互相依赖，数字必须对得上。
            matches = p.lastConnectedAt > 0 &&
                QDateTime::currentSecsSinceEpoch() - p.lastConnectedAt <= 7 * 24 * 60 * 60;
            break;
        case HostFilter::Kind::Group:
            matches = m_filter.groupIds.contains(p.groupId);
            break;
        }
        if (!matches)
            continue;
        if (!searchQueryMatches(query, p, groupNames.value(p.groupId)))
            continue;
        m_visibleProfiles << p;
    }

    if (m_sortMode == SortMode::Name) {
        std::sort(m_visibleProfiles.begin(), m_visibleProfiles.end(),
                   [](const ConnectionProfile &a, const ConnectionProfile &b) { return a.name < b.name; });
    } else {
        // 最近使用：lastConnectedAt 降序，没连过的(0)一律排最后，彼此之间
        // 再按名称稳定排序，不然每次刷新顺序都跟着 map 迭代顺序抖动。
        std::sort(m_visibleProfiles.begin(), m_visibleProfiles.end(),
                   [](const ConnectionProfile &a, const ConnectionProfile &b) {
                       if (a.lastConnectedAt != b.lastConnectedAt)
                           return a.lastConnectedAt > b.lastConnectedAt;
                       return a.name < b.name;
                   });
    }

    rebuildTable(previouslySelectedId);
    m_hitCountLabel->setText(
        tr("命中 %1 / %2 台").arg(m_visibleProfiles.size()).arg(all.size()));
}

void HostListView::rebuildTable(qint64 selectProfileId)
{
    // QTableWidget 的选中态是按行/列索引记的，不是按 QTableWidgetItem 对象
    // 记的——下面这个循环是"原地替换"每一行的 item(setItem 到同一个
    // row/col)，如果重建前恰好也是第 0 行被选中，Qt 会认为"选中的索引根本
    // 没变"，不会发 itemSelectionChanged，导致 DetailPanel 停留在重建前的
    // 旧数据上，点同一行也没反应(实测症状：切分组后详情面板没跟着换，得
    // 点别的行才会刷新)。selectProfileId 是调用方在改动 m_visibleProfiles
    // 之前就记好的"重建前选的是哪条"(按 id，不是行号——行号在重建后可能
    // 对应到完全不同的 profile)，这里重建完了按 id 找回同一条选中；如果
    // 这条 profile 在新的可见列表里已经不在了，才真正清空选中态。不管走
    // 哪条分支，最后都手动 emit 一次 selectionChanged()，不依赖 Qt 的信号
    // 是否真的被触发——调用方(DetailPanel)据此重新同步，保证选中态和显示
    // 的数据永远一致。
    const QVector<ConnectionGroup> groups = m_store->listGroups();
    QHash<qint64, QString> groupNames;
    for (const ConnectionGroup &g : groups)
        groupNames.insert(g.id, g.name);

    m_table->setRowCount(m_visibleProfiles.size());
    int rowToReselect = -1;
    for (int row = 0; row < m_visibleProfiles.size(); ++row) {
        const ConnectionProfile &p = m_visibleProfiles[row];
        if (selectProfileId != 0 && p.id == selectProfileId)
            rowToReselect = row;

        auto *nameItem = new QTableWidgetItem(p.favorite ? QStringLiteral("★ %1").arg(p.name) : p.name);
        m_table->setItem(row, 0, nameItem);

        auto *protoItem = new QTableWidgetItem(connectionProtocolCode(p.protocol).toUpper());
        protoItem->setFont(theme::monoFont(9));
        protoItem->setTextAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        m_table->setItem(row, 1, protoItem);

        auto *addressItem = new QTableWidgetItem(formatAddress(p));
        addressItem->setFont(theme::monoFont(9));
        m_table->setItem(row, 2, addressItem);

        m_table->setItem(row, 3, new QTableWidgetItem(groupNames.value(p.groupId)));

        QTableWidgetItem *statusItem = nullptr;
        if (m_connectedIds.contains(p.id)) {
            statusItem = new QTableWidgetItem(tr("已连接"));
            statusItem->setForeground(theme::accent700());
        } else {
            statusItem = new QTableWidgetItem(formatRelativeTime(p.lastConnectedAt));
            statusItem->setFont(theme::monoFont(9));
        }
        statusItem->setTextAlignment(Qt::AlignVCenter | Qt::AlignRight);
        m_table->setItem(row, 4, statusItem);
    }

    if (rowToReselect >= 0) {
        m_table->setCurrentCell(rowToReselect, 0);
    } else {
        m_table->clearSelection();
        m_table->setCurrentItem(nullptr);
    }
    emit selectionChanged();
}
