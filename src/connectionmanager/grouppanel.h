#pragma once

#include <QSet>
#include <QString>
#include <QVector>
#include <QWidget>

class ProfileStore;
class FilterRow;
class QVBoxLayout;

// 对应设计稿 2a 里"全部/收藏/分组"这一列——分组按 parent_id 渲染成嵌套树
// (缩进表示层级)，父分组的计数是自己 + 所有子孙分组下 profile 数的总和，
// 选中父分组时筛选范围也覆盖全部子孙(不然计数和实际筛选结果对不上)。
// 带子分组的行可以点箭头折叠/展开(m_collapsedGroupIds 记的是折叠状态，
// 默认全展开，跟之前行为一致)。
struct HostFilter
{
    // Ungrouped = 内置的"未分组"：所有 group_id 为 0 的连接都归它。它不是一个
    // 真实的分组行（数据库里没有这条记录），不能删、不能改名，所以单独一个
    // Kind 而不是 Group + 空集合。
    enum class Kind { All, Favorite, Recent, Group, Ungrouped };
    Kind kind = Kind::All;
    // Kind::Group 时：这条 profile 的 groupId 只要落在这个集合里就算命中——
    // 集合是"这个分组自己 + 它所有子孙分组"的 id，见 GroupPanel::rebuildRows()。
    QSet<qint64> groupIds;

    bool operator==(const HostFilter &other) const
    {
        return kind == other.kind && groupIds == other.groupIds;
    }
};

class GroupPanel : public QWidget
{
    Q_OBJECT

public:
    explicit GroupPanel(ProfileStore *store, QWidget *parent = nullptr);

    // profile/分组数据在别处(ConnectionDialog 保存后)变化时调用，重新
    // 统计每一行的计数。
    void reload();

    // IconRail 的"连接/最近/收藏"图标点击时调用，跟点 GroupPanel 自己的
    // 行是同一个入口——保持行高亮和 emit filterChanged() 只有这一份实现。
    void selectFilter(const HostFilter &filter);

signals:
    void filterChanged(const HostFilter &filter);
    // 右键菜单里点了"删除分组"。确认与落库在 ConnectionManagerView 做——
    // 只有它同时知道列表、详情和刷新链路。profileCount 是整棵子树（含子分组）
    // 下的连接数，subGroupCount 是后代分组数。
    void groupDeleteRequested(qint64 groupId, const QString &name, int profileCount, int subGroupCount);

private:
    struct RowEntry
    {
        FilterRow *row;
        HostFilter filter;
        QString label;
    };

    void rebuildRows();
    void focusAdjacentRow(FilterRow *from, int delta);
    void applySearchText(const QString &text);

    ProfileStore *m_store = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    QVector<RowEntry> m_rows;
    HostFilter m_currentFilter;
    QSet<qint64> m_collapsedGroupIds;
};
