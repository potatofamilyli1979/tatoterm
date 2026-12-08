#pragma once

#include <QSet>
#include <QVector>
#include <QWidget>
#include <optional>

#include "connectionmanager/grouppanel.h"
#include "core/connectionprofile.h"

class ProfileStore;
class QLineEdit;
class QTableWidget;
class QLabel;
class QPushButton;
class QToolButton;
class QButtonGroup;
class QStyledItemDelegate;

// 中间主机列表——对应设计稿 2a 的"主机列表"区。Phase 1 的搜索是纯文本
// 子串匹配(名称/地址/标签)，设计稿里 `group:xxx proto:ssh 文本` 这种
// token 查询语法(architecture doc 里规划的 connectionmanager/searchquery.*)
// 留到真的需要更精细筛选时再加，现在的分组/收藏筛选已经由 GroupPanel
// 覆盖了最常用的场景。
class HostListView : public QWidget
{
    Q_OBJECT

public:
    // 对应设计稿右上角"最近使用/名称"分段控件——Recent 按 lastConnectedAt
    // 降序(没连过的排最后)，Name 按名称字典序。
    enum class SortMode { Recent, Name };

    explicit HostListView(ProfileStore *store, QWidget *parent = nullptr);

    void reload(); // profile 数据变化后调用
    // 把键盘焦点放到顶部搜索框（主窗口启动时用）。
    void focusSearch();
    void setFilter(const HostFilter &filter);
    void setConnectedProfileIds(const QSet<qint64> &ids);

    std::optional<ConnectionProfile> selectedProfile() const;

protected:
    // 装在 m_table 上，专门接 Enter/Return 键(双击那半已经有了，回车这半
    // 之前完全没接)；同时也装在 m_table->viewport() 上接 Leave 事件，鼠标
    // 移出整个表格区域时清空悬停高亮的行号——见 HoverRowDelegate 的注释。
    bool eventFilter(QObject *watched, QEvent *event) override;
    // 发行版图标是按主题色烘进位图的（见 style/osicons.h），深浅色切换后要
    // 重新生成一遍，否则会一直用旧主题的颜色。
    void changeEvent(QEvent *event) override;

signals:
    void newConnectionRequested();
    void newLocalTerminalRequested();
    void importSshConfigRequested();
    // 工具栏「批量执行…」：多主机跑同一条命令。
    void batchRunRequested();
    // 工具栏「部署」：plan/apply/rollback。
    void deployRequested();
    void selectionChanged(); // 调用方用 selectedProfile() 取当前选中的是哪条
    void connectRequested(qint64 profileId);
    void editRequested(qint64 profileId);
    // 右键菜单 / Delete 键 / 详情面板的删除入口最终都汇到这里，由
    // ConnectionManagerView 做确认和落库（它知道这条 profile 有没有会话开着）。
    void deleteRequested(qint64 profileId);
    // 点了星标列切换收藏。列表自己已经重建过了，这个信号只是让外层把左侧
    // "收藏"那一行的计数刷新掉（见 ConnectionManagerView 的接线）。
    void favoriteToggled();

private:
    void applyFilters();
    void setSortMode(SortMode mode);
    // selectProfileId：重建完之后要尝试恢复选中的那条 profile id(0 = 不
    // 恢复，直接清空选中态)——调用方必须在自己改动 m_visibleProfiles 之前
    // 就用旧列表算好这个值，见调用点的注释。
    void rebuildTable(qint64 selectProfileId = 0);

    ProfileStore *m_store = nullptr;
    QTableWidget *m_table = nullptr;
    QLineEdit *m_search = nullptr;
    QLabel *m_hitCountLabel = nullptr;
    QLabel *m_shortcutHint = nullptr;
    void updateShortcutHint();
    QToolButton *m_sortRecentButton = nullptr;
    QToolButton *m_sortNameButton = nullptr;
    QStyledItemDelegate *m_hoverDelegate = nullptr; // 实际类型是 hostlistview.cpp 里的 HoverRowDelegate

    HostFilter m_filter;
    SortMode m_sortMode = SortMode::Recent;
    QSet<qint64> m_connectedIds;
    QVector<ConnectionProfile> m_visibleProfiles; // 行号 -> profile，跟表格行一一对应
};
