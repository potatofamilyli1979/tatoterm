#pragma once

#include <QByteArray>
#include <QVector>

// 重启/崩溃后恢复窗口布局用的快照：tab 顺序、当前 tab、每个 tab 的侧栏状态、
// 窗口几何与最大化状态。不包含进程/命令历史——恢复的是"重新连上的会话"。
struct SessionLayoutEntry
{
    qint64 profileId = 0; // 0 = 本地终端
    bool sidePanel = false;
};

struct SessionLayout
{
    QVector<SessionLayoutEntry> tabs;
    int activeIndex = -1; // -1 = 连接 tab，否则是 tabs 的下标
    QByteArray geometry;  // QWidget::saveGeometry()
    bool maximized = false;

    QByteArray toJson() const;
    static SessionLayout fromJson(const QByteArray &json, bool *ok = nullptr);
};
