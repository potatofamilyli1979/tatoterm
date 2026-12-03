#pragma once

#include <QList>
#include <QPoint>
#include <QVector>
#include <QWidget>

class TabItem;
class QHBoxLayout;
class QToolButton;

// 纯粹的 tab 条——只管 tab 本身(连接 tab + 若干 session tab)的增删/切换/
// 视觉状态，不知道窗口拖拽、最小化/最大化/关闭这些窗口级按钮的存在，那些
// 由 app/topbar.h 组合 TabBar 时另外加。具体每个 session tab 显示什么协议/
// 标题/连接状态，由调用方(SessionWindow)在对应 SessionView 的信号触发时
// 主动调 setTab* 系列方法推送，TabBar 自己不持有 SessionView。
class TabBar : public QWidget
{
    Q_OBJECT

public:
    static constexpr int kConnectionTabId = -1;

    explicit TabBar(QWidget *parent = nullptr);

    // 新建一个 session tab，返回它的 id(>=0，自增分配，不会复用)。
    int addSessionTab();
    void removeSessionTab(int tabId);

    // tabId 传 kConnectionTabId 或某个已存在的 session tab id；传一个已经
    // 不存在的 id(比如目标 tab 刚被关闭)会退回连接 tab。
    void setActiveTab(int tabId);
    int activeTab() const { return m_activeTab; }

    void setTabProtocolCode(int tabId, const QString &code);
    void setTabTitle(int tabId, const QString &title);
    // 发行版图标（os-release ID）。空字符串 = 不画。见 TabItem::setOsIcon()。
    void setTabOsIcon(int tabId, const QString &osId);
    void setTabConnected(int tabId, bool connected);
    void setTabStatusText(int tabId, const QString &text); // 空字符串=清除，改回圆点

    QList<int> sessionTabIds() const;
    // 最近使用顺序，最前是当前激活的 tab；用于 Ctrl+Tab 循环切换。
    QList<int> mruOrder() const { return m_mru; }

signals:
    void activeTabChanged(int tabId);
    void tabCloseRequested(int tabId);
    void newTabRequested();
    // 见 TabItem::previewRequested() 的注释——这里补上是哪个 tab、以及
    // 弹出位置(tab 底部左下角的全局坐标，调用方用来定位预览浮层)。
    void tabPreviewRequested(int tabId, QPoint globalPos);
    void tabPreviewHideRequested();

private:
    struct Entry
    {
        int id;
        TabItem *item;
    };

    Entry *findEntry(int tabId);
    void applyActiveVisuals();
    void touchMru(int tabId);

    QHBoxLayout *m_layout = nullptr;
    TabItem *m_connectionItem = nullptr;
    QToolButton *m_newTabButton = nullptr;
    QVector<Entry> m_sessions;
    int m_activeTab = kConnectionTabId;
    int m_nextTabId = 0;
    QList<int> m_mru;
};
