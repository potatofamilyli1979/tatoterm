#include "core/layoututils.h"
#include "connectionmanager/grouppanel.h"

#include <QAction>
#include <QDateTime>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>
#include <functional>

#include "connectionmanager/filterrow.h"
#include "core/profilestore.h"
#include "style/osicons.h"
#include "style/theme.h"

namespace
{
QLabel *makeSectionHeading(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("SectionHeading"));
    return label;
}
} // namespace

GroupPanel::GroupPanel(ProfileStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    setFixedWidth(theme::kGroupPanelWidth);
    setAttribute(Qt::WA_StyledBackground, true);
    // 边框/宽度/#SectionHeading 的字体都交给 assets/qss/tatoterm-light.qss
    // 的 #GroupPanel 规则，不再本地拼。
    setObjectName(QStringLiteral("GroupPanel"));

    auto *outer = new QVBoxLayout(this);
    // 右边留出 1px 给 QSS 里 #GroupPanel 的 border-right(分组和连接列表之间那条竖线)。
    // QSS 边框画在这个 widget 自己的矩形里，但普通 QWidget 的布局不会因为边框自动
    // 缩进内容区——边距是 0 的话，下面那个 QScrollArea 铺满整个宽度，它的 viewport
    // 自己填底色，正好把最右边那一列边框像素盖掉，竖线就只剩搜索框那一小段(或者
    // 整条都看不见)。这里的 1 要跟 QSS 里边框宽度一致。
    outer->setContentsMargins(0, 0, 1, 0);
    outer->setSpacing(0);

    auto *searchWrap = new QWidget(this);
    searchWrap->setAttribute(Qt::WA_StyledBackground, true);
    searchWrap->setObjectName(QStringLiteral("groupPanelSearchWrap"));
    theme::styleDynamic(searchWrap, [searchWrap]() {
        searchWrap->setStyleSheet(QStringLiteral("#groupPanelSearchWrap { border-bottom: 1px solid %1; }")
                                       .arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *searchLayout = new QVBoxLayout(searchWrap);
    searchLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    auto *search = new QLineEdit(searchWrap);
    search->setPlaceholderText(tr("筛选分组"));
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, this, &GroupPanel::applySearchText);
    searchLayout->addWidget(search);
    outer->addWidget(searchWrap);

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    // 整块滚动区不要抢焦点——焦点要落到一行一行的 FilterRow 上。
    scrollArea->setFocusPolicy(Qt::NoFocus);
    scrollArea->setFrameShape(QFrame::NoFrame);
    auto *rowsHost = new QWidget();
    m_rowsLayout = new QVBoxLayout(rowsHost);
    m_rowsLayout->setContentsMargins(0, theme::kSpace2(), 0, theme::kSpace2());
    m_rowsLayout->setSpacing(0);
    m_rowsLayout->addStretch(1);
    rowsHost->setFocusPolicy(Qt::NoFocus);
    scrollArea->setWidget(rowsHost);
    outer->addWidget(scrollArea, 1);

    rebuildRows();
}

void GroupPanel::reload()
{
    // 当前选中的分组可能刚刚被删掉（或者在别的设备上被删了，同步下来之后）。
    // 不处理的话筛选集合里还留着已删除的 id，列表会一直显示 0 条，用户只
    // 会觉得"分组删了但列表空了"。退回"全部主机"。
    if (m_currentFilter.kind == HostFilter::Kind::Group) {
        QSet<qint64> existing;
        for (const ConnectionGroup &g : m_store->listGroups())
            existing.insert(g.id);
        bool stillThere = false;
        for (qint64 id : m_currentFilter.groupIds) {
            if (existing.contains(id)) {
                stillThere = true;
                break;
            }
        }
        if (!stillThere) {
            m_currentFilter = HostFilter{HostFilter::Kind::All, {}};
            rebuildRows();
            emit filterChanged(m_currentFilter);
            return;
        }
    }
    rebuildRows();
}

void GroupPanel::rebuildRows()
{
    // 清掉除了最后一个 stretch 之外的所有旧内容(FilterRow + 分区标题)。
    // 只在这里销毁，不要再对 m_rows 里的指针额外销毁一次——那样会对同一个
    // 对象删两次。clearLayout() 用的是 deleteLater()，理由见它的注释。
    layoututils::clearLayout(m_rowsLayout, 1);
    m_rows.clear();

    const QVector<ConnectionProfile> profiles = m_store->listProfiles();
    const QVector<ConnectionGroup> groups = m_store->listGroups();

    constexpr qint64 kRecentWindowSecs = 7 * 24 * 60 * 60;
    const qint64 now = QDateTime::currentSecsSinceEpoch();

    int favoriteCount = 0;
    int recentCount = 0;
    int ungroupedCount = 0;
    QHash<qint64, int> directCount; // 只统计直接挂在这个分组下的 profile 数，子孙分组的不算
    for (const ConnectionProfile &p : profiles) {
        if (p.favorite)
            ++favoriteCount;
        if (p.lastConnectedAt > 0 && now - p.lastConnectedAt <= kRecentWindowSecs)
            ++recentCount;
        if (p.groupId == 0)
            ++ungroupedCount;
        else
            directCount[p.groupId] = directCount.value(p.groupId, 0) + 1;
    }

    // parentId -> 直接子分组列表(listGroups() 本身已按名称排序，子分组
    // 列表继承这个顺序，不用再排一次)。
    QHash<qint64, QVector<ConnectionGroup>> childrenByParent;
    for (const ConnectionGroup &g : groups)
        childrenByParent[g.parentId].append(g);

    // 每个分组"自己 + 所有子孙"的 id 集合——父分组的计数/筛选范围都要覆盖
    // 子孙，不然界面上写着 128 台，点进去却因为 profile 实际上都挂在子
    // 分组下而显示 0 条，数字和结果对不上。用 memo 避免同一个分组在深层
    // 嵌套时被重复展开好几遍。
    QHash<qint64, QSet<qint64>> descendantsMemo;
    std::function<const QSet<qint64> &(qint64)> resolveDescendants = [&](qint64 id) -> const QSet<qint64> & {
        auto it = descendantsMemo.find(id);
        if (it != descendantsMemo.end())
            return it.value();
        QSet<qint64> &set = descendantsMemo[id];
        set.insert(id);
        for (const ConnectionGroup &child : childrenByParent.value(id))
            set.unite(resolveDescendants(child.id));
        return set;
    };

    auto addRow = [this](const QString &label, int count, const HostFilter &filter, int depth, qint64 groupId,
                          bool hasChildren, int subGroupCount) {
        auto *row = new FilterRow(label, this);
        connect(row, &FilterRow::moveFocus, this,
                [this, row](int delta) { focusAdjacentRow(row, delta); });
        row->setCount(count);
        row->setIndent(depth * 12);
        row->setSelected(filter == m_currentFilter);
        if (hasChildren) {
            row->setCollapsible(true);
            row->setCollapsed(m_collapsedGroupIds.contains(groupId));
            connect(row, &FilterRow::collapseToggled, this, [this, groupId]() {
                if (!m_collapsedGroupIds.remove(groupId))
                    m_collapsedGroupIds.insert(groupId);
                rebuildRows();
            });
        }
        connect(row, &FilterRow::clicked, this, [this, filter]() { selectFilter(filter); });
        // 只有真实分组（groupId != 0）才有右键菜单；"未分组"是内置的固定行，
        // 不能删也不能改名。
        if (groupId != 0) {
            row->setContextMenuPolicy(Qt::CustomContextMenu);
            QWidget *rowWidget = row;
            connect(row, &QWidget::customContextMenuRequested, this,
                    [this, rowWidget, groupId, label, count, subGroupCount](const QPoint &pos) {
                        QMenu menu(this);
                        QAction *deleteAction = menu.addAction(
                            osicons::tintedResource(QStringLiteral(":/icons/trash.svg"), theme::text(), 16),
                            tr("删除分组"));
                        if (menu.exec(rowWidget->mapToGlobal(pos)) == deleteAction)
                            emit groupDeleteRequested(groupId, label, count, subGroupCount);
                    });
        }
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, row);
        m_rows.append({row, filter, label});
    };

    m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(tr("全部"), this));
    addRow(tr("全部主机"), profiles.size(), HostFilter{HostFilter::Kind::All, {}}, 0, 0, false, 0);
    addRow(tr("收藏"), favoriteCount, HostFilter{HostFilter::Kind::Favorite, {}}, 0, 0, false, 0);
    addRow(tr("最近 7 天"), recentCount, HostFilter{HostFilter::Kind::Recent, {}}, 0, 0, false, 0);

    // "分组"这一段**始终显示**：里面第一行是内置的"未分组"，这是所有
    // group_id 为 0 的连接的默认归属，不能删除。即使一个用户分组都没有，
    // 这一行也要在——否则用户没法直接筛"哪些连接还没分组"。
    m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(tr("分组"), this));
    addRow(tr("未分组"), ungroupedCount, HostFilter{HostFilter::Kind::Ungrouped, {}}, 0, 0, false, 0);

    // 按 parentId==0 的顶层分组开始，递归铺开整棵树；带子分组的行可以
    // 折叠，折叠时跳过对它子树的递归渲染(计数行本身还是按全部子孙算，
    // 折起来只是不铺开显示，不影响数字)。
    std::function<void(qint64, int)> renderLevel = [&](qint64 parentId, int depth) {
        for (const ConnectionGroup &g : childrenByParent.value(parentId)) {
            const QSet<qint64> &ids = resolveDescendants(g.id);
            int total = 0;
            for (qint64 id : ids)
                total += directCount.value(id, 0);
            const bool hasChildren = !childrenByParent.value(g.id).isEmpty();
            addRow(g.name, total, HostFilter{HostFilter::Kind::Group, ids}, depth, g.id, hasChildren,
                   ids.size() - 1);
            if (!hasChildren || !m_collapsedGroupIds.contains(g.id))
                renderLevel(g.id, depth + 1);
        }
    };
    renderLevel(0, 0);
}

void GroupPanel::selectFilter(const HostFilter &filter)
{
    m_currentFilter = filter;
    for (RowEntry &entry : m_rows)
        entry.row->setSelected(entry.filter == filter);
    emit filterChanged(filter);
}

void GroupPanel::applySearchText(const QString &text)
{
    // 只筛分组行，"全部主机"/"收藏"这两个固定入口一直显示。
    for (RowEntry &entry : m_rows) {
        if (entry.filter.kind != HostFilter::Kind::Group)
            continue;
        entry.row->setVisible(text.isEmpty() || entry.label.contains(text, Qt::CaseInsensitive));
    }
}


void GroupPanel::focusAdjacentRow(FilterRow *from, int delta)
{
    int index = -1;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).row == from) {
            index = i;
            break;
        }
    }
    if (index < 0)
        return;
    for (int i = index + delta; i >= 0 && i < m_rows.size(); i += delta) {
        if (m_rows.at(i).row->isVisible()) {
            m_rows.at(i).row->setFocus(Qt::TabFocusReason);
            return;
        }
    }
}
