#include "core/layoututils.h"
#include "knowledgebase/kbcategorypanel.h"

#include <QDateTime>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QVBoxLayout>
#include <functional>

#include "connectionmanager/filterrow.h"
#include "knowledgebase/kbdocument.h"
#include "knowledgebase/kbdocumentstore.h"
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

KbCategoryPanel::KbCategoryPanel(KbDocumentStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    setFixedWidth(theme::kGroupPanelWidth);
    setAttribute(Qt::WA_StyledBackground, true);
    // objectName 直接复用 GroupPanel 的，边框/宽度/SectionHeading 字体都交给
    // 现成的 QSS，见头文件注释。
    setObjectName(QStringLiteral("GroupPanel"));

    auto *outer = new QVBoxLayout(this);
    // 右边留 1px 给 QSS 里 #GroupPanel 的 border-right(分类和文档列表之间那条竖线)——
    // 跟连接管理器的分组面板同一个问题：边距是 0 的话，下面那个 QScrollArea 的 viewport
    // 自己填底色，正好盖掉最右边那一列边框像素，竖线就看不见了。宽度要跟 QSS 一致。
    outer->setContentsMargins(0, 0, 1, 0);
    outer->setSpacing(0);

    auto *searchWrap = new QWidget(this);
    searchWrap->setAttribute(Qt::WA_StyledBackground, true);
    searchWrap->setObjectName(QStringLiteral("groupPanelSearchWrap"));
    theme::styleDynamic(searchWrap, [searchWrap]() {
        searchWrap->setStyleSheet(
            QStringLiteral("#groupPanelSearchWrap { border-bottom: 1px solid %1; }").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *searchLayout = new QVBoxLayout(searchWrap);
    searchLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    auto *search = new QLineEdit(searchWrap);
    m_searchEdit = search;
    search->setPlaceholderText(tr("全文搜索"));
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, this, &KbCategoryPanel::searchTextChanged);
    searchLayout->addWidget(search);
    outer->addWidget(searchWrap);

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    auto *rowsHost = new QWidget();
    m_rowsLayout = new QVBoxLayout(rowsHost);
    m_rowsLayout->setContentsMargins(0, theme::kSpace2(), 0, theme::kSpace2());
    m_rowsLayout->setSpacing(0);
    m_rowsLayout->addStretch(1);
    scrollArea->setWidget(rowsHost);
    outer->addWidget(scrollArea, 1);

    rebuildRows();
}

void KbCategoryPanel::reload()
{
    rebuildRows();
}

void KbCategoryPanel::rebuildRows()
{
    layoututils::clearLayout(m_rowsLayout, 1);
    m_rows.clear();

    const QVector<KbDocument> docs = m_store->listDocuments();
    constexpr qint64 kRecentWindowMs = 7LL * 24 * 60 * 60 * 1000;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    int recentCount = 0;
    int unsyncedCount = 0;
    int sharedTeamCount = 0;
    int sharedPublicCount = 0;
    QHash<QString, int> directCount; // 直接挂在这个分类路径下的文档数(不含子孙)
    QHash<QString, int> tagCounts;
    for (const KbDocument &d : docs) {
        if (d.updatedAt > 0 && now - d.updatedAt <= kRecentWindowMs)
            ++recentCount;
        if (d.unsynced())
            ++unsyncedCount;
        if (d.shareScope == KbShareScope::Team)
            ++sharedTeamCount;
        else if (d.shareScope == KbShareScope::Public)
            ++sharedPublicCount;
        if (!d.categoryPath.isEmpty())
            directCount[d.categoryPath] = directCount.value(d.categoryPath, 0) + 1;
        for (const QString &tag : d.tags)
            tagCounts[tag] = tagCounts.value(tag, 0) + 1;
    }

    // 分类路径按 "/" 切出层级：parent -> 直接子分类列表。
    QHash<QString, QVector<QString>> childrenByParent;
    QSet<QString> allPaths;
    for (auto it = directCount.constBegin(); it != directCount.constEnd(); ++it) {
        QString path = it.key();
        while (!path.isEmpty()) {
            allPaths.insert(path);
            const int slash = path.lastIndexOf(QLatin1Char('/'));
            const QString parent = slash >= 0 ? path.left(slash) : QString();
            if (!childrenByParent[parent].contains(path))
                childrenByParent[parent].append(path);
            path = parent;
        }
    }
    for (auto &list : childrenByParent)
        std::sort(list.begin(), list.end());

    // 每个分类路径"自己+所有子孙"的集合，父分类的计数/筛选范围都要覆盖子孙。
    QHash<QString, QSet<QString>> descendantsMemo;
    std::function<const QSet<QString> &(const QString &)> resolveDescendants =
        [&](const QString &path) -> const QSet<QString> & {
        auto it = descendantsMemo.find(path);
        if (it != descendantsMemo.end())
            return it.value();
        QSet<QString> &set = descendantsMemo[path];
        set.insert(path);
        for (const QString &child : childrenByParent.value(path))
            set.unite(resolveDescendants(child));
        return set;
    };

    auto addRow = [this](const QString &label, int count, const KbFilter &filter, int depth, const QString &path,
                          bool hasChildren) {
        auto *row = new FilterRow(label, this);
        row->setCount(count);
        row->setIndent(depth * 12);
        row->setSelected(filter == m_currentFilter);
        if (hasChildren) {
            row->setCollapsible(true);
            row->setCollapsed(m_collapsedCategories.contains(path));
            connect(row, &FilterRow::collapseToggled, this, [this, path]() {
                if (!m_collapsedCategories.remove(path))
                    m_collapsedCategories.insert(path);
                rebuildRows();
            });
        }
        connect(row, &FilterRow::clicked, this, [this, filter]() { selectFilter(filter); });
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, row);
        m_rows.append({row, filter, label});
    };

    m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(tr("全部"), this));
    addRow(tr("全部文档"), docs.size(), KbFilter{KbFilter::Kind::All, {}, {}}, 0, {}, false);
    addRow(tr("最近编辑"), recentCount, KbFilter{KbFilter::Kind::RecentEdited, {}, {}}, 0, {}, false);
    auto *unsyncedRow = new FilterRow(tr("待同步"), this);
    unsyncedRow->setCount(unsyncedCount);
    unsyncedRow->setCountAccent(true);
    const KbFilter unsyncedFilter{KbFilter::Kind::Unsynced, {}, {}};
    unsyncedRow->setSelected(unsyncedFilter == m_currentFilter);
    connect(unsyncedRow, &FilterRow::clicked, this, [this, unsyncedFilter]() { selectFilter(unsyncedFilter); });
    m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, unsyncedRow);
    m_rows.append({unsyncedRow, unsyncedFilter, tr("待同步")});
    // 团队共享/公开共享——**我自己**共享出去的文档，按 shareScope 筛本地
    // 文档，见 kbdocument.h。
    addRow(tr("团队共享"), sharedTeamCount, KbFilter{KbFilter::Kind::SharedTeam, {}, {}}, 0, {}, false);
    addRow(tr("公开共享"), sharedPublicCount, KbFilter{KbFilter::Kind::SharedPublic, {}, {}}, 0, {},
           false);

    // 共享给我——**别人**共享出来的。计数传 -1(FilterRow 的约定：负数=不显示
    // 计数，见 connectionmanager/filterrow.h)：这些文档不在本地，要发一次网络
    // 请求才知道有多少，为了一个角标在面板每次 reload 时都打两次请求不划算；
    // 点进去自然会看到"共 N 篇"。传 0 会实打实画出一个"0"，比不显示更糟。
    m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(tr("共享给我"), this));
    addRow(tr("团队的"), -1, KbFilter{KbFilter::Kind::SharedWithMeTeam, {}, {}}, 0, {}, false);
    addRow(tr("公开的"), -1, KbFilter{KbFilter::Kind::SharedWithMePublic, {}, {}}, 0, {}, false);

    if (!allPaths.isEmpty()) {
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(tr("分类"), this));
        std::function<void(const QString &, int)> renderLevel = [&](const QString &parent, int depth) {
            for (const QString &path : childrenByParent.value(parent)) {
                const QSet<QString> &descendants = resolveDescendants(path);
                int total = 0;
                for (const QString &p : descendants)
                    total += directCount.value(p, 0);
                const bool hasChildren = !childrenByParent.value(path).isEmpty();
                const QString label = path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
                addRow(label, total, KbFilter{KbFilter::Kind::Category, descendants, {}}, depth, path, hasChildren);
                if (!hasChildren || !m_collapsedCategories.contains(path))
                    renderLevel(path, depth + 1);
            }
        };
        renderLevel(QString(), 0);
    }

    if (!tagCounts.isEmpty()) {
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(tr("标签"), this));
        QStringList tagNames = tagCounts.keys();
        std::sort(tagNames.begin(), tagNames.end());
        for (const QString &tag : std::as_const(tagNames))
            addRow(tag, tagCounts.value(tag), KbFilter{KbFilter::Kind::Tag, {}, tag}, 0, {}, false);
    }
}

void KbCategoryPanel::selectFilter(const KbFilter &filter)
{
    m_currentFilter = filter;
    for (RowEntry &entry : m_rows)
        entry.row->setSelected(entry.filter == filter);
    emit filterChanged(filter);
}

void KbCategoryPanel::clearSearch()
{
    if (m_searchEdit != nullptr && !m_searchEdit->text().isEmpty())
        m_searchEdit->clear(); // textChanged 会把空串转发给 KbDocListPanel
}

// 这里以前照抄 GroupPanel::applySearchText()，筛的是这个面板自己的分类/标签
// 行——那是"筛选分组"那种搜索框该有的行为，跟这个搜索框的"全文搜索"文案对不上
// (全文搜索该搜的是文档标题/正文，不是分类/标签这几个字本身)，已经删掉这个
// 方法。构造函数里搜索框的 textChanged 现在直接转发 searchTextChanged 信号，
// 真正的过滤交给 KbDocFilterProxyModel(见 KbView 里的信号连接)。
