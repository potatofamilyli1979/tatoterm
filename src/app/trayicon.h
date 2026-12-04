#pragma once

#include <QObject>
#include <QStringList>

class QSystemTrayIcon;
class QMenu;

// 托盘图标 + 基础菜单。Phase 0 范围按 docs/ARCHITECTURE.md 定的
// "新建本地终端 / 打开连接管理器 / 退出"三项，最近会话/收藏/同步状态等
// 完整菜单是 Phase 1/6 的工作。
//
// 托盘左键点击：有窗口就激活置前，没有就新建窗口停在连接 tab——两种情况
// 在这里都发 openConnectionManagerRequested()，由 main.cpp 里的
// ensureWindow() 统一处理"有没有窗口"这个判断，TrayIcon 自己不持有窗口
// 指针。
class TrayIcon : public QObject
{
    Q_OBJECT

public:
    explicit TrayIcon(QObject *parent = nullptr);

    void show();
    // 系统级通知（命令完成等）。没有托盘/系统不支持消息时静默忽略。
    void notify(const QString &title, const QString &body);
    // main.cpp 里那一个实例；会话侧发通知用。
    static TrayIcon *instance();

    // "后台保持"的会话(交互规格"关窗口"一条)——main.cpp 在
    // aboutToShowMenu() 里调这个刷新子菜单内容，titles 为空就把这个子
    // 菜单整个隐藏掉，不留一个空的、点了没反应的入口。
    void setBackgroundSessions(const QStringList &titles);

signals:
    void newLocalTerminalRequested();
    // 托盘左键单击("托盘左键单击 = 打开本地终端"时)。跟菜单里的"新建本地终端"分开：
    // 菜单那一项顾名思义每次都新建，而左键是随手点的，已经有终端开着就该切过去，
    // 不然点几次就攒出几个一模一样的空终端。
    void openLocalTerminalRequested();
    void openConnectionManagerRequested();
    void quitRequested();
    // 右键菜单真正弹出之前触发——main.cpp 借这个时机调
    // setBackgroundSessions() 把列表刷新成最新的，不用自己另外维护一份
    // "菜单什么时候可能显示"的判断。
    void aboutToShowMenu();
    // index 对应 setBackgroundSessions() 传入 titles 时的顺序。
    void backgroundSessionActivateRequested(int index);

private:
    QSystemTrayIcon *m_icon = nullptr;
    QMenu *m_menu = nullptr;
    QMenu *m_backgroundMenu = nullptr;
};
