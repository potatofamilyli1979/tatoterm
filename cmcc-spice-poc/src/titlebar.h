#pragma once

#include <QPoint>
#include <QWidget>

#include "actiontoolbar.h"

class QLabel;
class QToolButton;

// TitleBar:替代系统标题栏的自绘标题栏——用户明确要求"隐藏系统标题栏,
// 显示自定义标题栏",所以顶层窗口(MainWindow)会设置
// Qt::FramelessWindowHint 去掉系统装饰,这个 widget 就是补回来的那部分:
// 标题文字 + ActionToolbar(发送按键/USB重定向/全屏)+ 最小化/最大化还原/
// 关闭。
//
// 窗口拖动:改回用 Qt 5.15 的 QWindow::startSystemMove()(mousePressEvent
// 里优先尝试),不再是纯手动按位移量算——这是一次返工,记录一下前因后果:
//
// 最初就是用 startSystemMove()/startSystemResize() 这对 API 的,后来因为
// 缩放(startSystemResize())在用户的机器上完全没反应,怀疑是"把移动/缩放
// 操作交给窗口管理器接管期间,Qt 自己内部的鼠标抓取状态跟窗口管理器的
// 原生抓取对不上",连"移动"这一半也一起换成了纯手动算位移、只用标准鼠标
// 事件。但排查"标题栏拖不动窗口"这个问题时,用户提供的真实日志把这个假设
// 推翻了:mouseMoveEvent 里每一次调用 window()->move(target) 之后立刻回读
// window()->pos(),读回来的值跟 target 精确一致,但窗口在屏幕上纹丝不动。
// 这说明不是位移算法错了、也不是事件没送到位——是 Qt/QPA 这一层"以为"
// 自己已经把窗口挪过去了(内部几何缓存被正确更新、pos() 读出来自洽),但
// 这个"挪动"请求根本没有真正传达给窗口系统。这正是原生 Wayland 协议
// (xdg-shell)的已知限制:顶层窗口压根没有"客户端指定绝对屏幕坐标"这个
// 操作,唯一被允许的是"客户端告诉合成器'用户现在要开始交互式移动了,你
// 接管'"(xdg_toplevel::move 请求),窗口具体挪到哪由合成器自己决定/绘制
// ——QWidget::move() 在这种环境下从始至终都不可能真正移动窗口,不管怎么
// 改进事件处理逻辑都没用。startSystemMove() 走的正是这条"通知合成器接管"
// 的路径,是这种环境下客户端唯一能真正移动自己窗口的方式。
//
// 缩放(边缘拖拽改变大小)不受这个限制——xdg-shell 协议本身支持客户端
// 通过 set_window_geometry/ack_configure 请求自己的尺寸,MainWindow 里
// 手动算位移改 setGeometry() 的缩放逻辑已经用真实机器验证过可以正常
// 工作,所以只把"移动"这一半换回 startSystemMove(),缩放继续保持不变、
// 不要跟着一起改。startSystemMove() 在极少数场景下可能不可用(比如
// windowHandle() 还没建立好),返回 false 的话退回到手动追踪位移这条路径
// 兜底,不会比现在更差。
class TitleBar : public QWidget
{
    Q_OBJECT

public:
    explicit TitleBar(QWidget *parent = nullptr);

    void setTitleText(const QString &text);
    void setFullscreenState(bool isFullscreen);
    void setMaximizedState(bool isMaximized);

signals:
    void sendKeyComboRequested(ActionToolbar::KeyCombo combo);
    void usbRedirectRequested();
    void sharedFolderRequested();
    void screenshotRequested();
    void relativeMouseModeRequested();
    void fullscreenToggleRequested();
    void minimizeRequested();
    void maximizeRestoreRequested();
    void closeRequested();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QLabel *m_titleLabel = nullptr;
    ActionToolbar *m_toolbar = nullptr;
    QToolButton *m_maximizeButton = nullptr;
    bool m_isMaximized = false;

    bool m_dragging = false;
    QPoint m_dragStartGlobalPos;
    QPoint m_dragStartWindowPos;
};
