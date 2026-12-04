#pragma once

#include <QPoint>
#include <QWidget>

class TabBar;
class WindowControlButton;

// 整条 40px 高的顶栏——logo 方块 + TabBar(纯 tab 逻辑) + 可拖拽空白区(撑开
// 窗口移动区) + 窗口控制按钮(—/□/✕)。对应设计稿"tab 条并入自绘标题栏，
// 省掉一整条菜单栏"这条结构决定(见 docs/ARCHITECTURE.md 第 2 节)。
//
// 窗口拖动实现直接照搬 cmcc-spice-poc 的 TitleBar(见
// ../../cmcc-spice-poc/src/titlebar.cpp 顶部注释里那次"改回
// startSystemMove()"的完整踩坑记录：纯手动 move() 在原生 Wayland
// 下不会真正移动窗口，必须走 QWindow::startSystemMove()，不可用时才退回
// 手动追踪位移兜底)。边缘缩放不在这里处理，是 SessionWindow 自己的事
// (同样照搬自 cmcc-spice-poc 的 MainWindow::eventFilter())。
class TopBar : public QWidget
{
    Q_OBJECT

public:
    explicit TopBar(QWidget *parent = nullptr);

    TabBar *tabBar() const { return m_tabBar; }
    void setMaximizedState(bool isMaximized);

signals:
    void minimizeRequested();
    void maximizeRestoreRequested();
    void closeRequested();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    TabBar *m_tabBar = nullptr;
    WindowControlButton *m_maximizeButton = nullptr;

    bool m_dragging = false;
    QPoint m_dragStartGlobalPos;
    QPoint m_dragStartWindowPos;
};
