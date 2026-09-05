#pragma once

#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QWidget>

#include "actiontoolbar.h"

class TitleBar;
class FullscreenOverlay;
class SpiceView;
class SpiceClient;
class UsbRedirectDialog;
class SharedFolderDialog;
class QLabel;
class QTimer;
class QVBoxLayout;

// MainWindow:整个程序的顶层窗口——无边框(Qt::FramelessWindowHint,系统
// 标题栏/边框整个不要了),自己补一条 TitleBar,内容区是 SpiceView,底下
// 留一条极简状态栏(替代原来 QMainWindow::statusBar() 的两个状态文字)。
// 全屏时 TitleBar 和状态栏都收起来,换成 FullscreenOverlay 这条悬浮在
// 顶部、鼠标靠近才出现的工具条。
//
// 窗口移动/缩放:优先用 Qt 5.15 的 QWindow::startSystemMove()/
// startSystemResize()(标题栏拖动在 titlebar.cpp 里、边缘缩放在
// eventFilter() 里各自调用),不可用时退回手动按位移量算geometry的兜底
// 路径。这是几轮排查下来最终定下来的方案,记录一下走过的弯路:
//
// 最初就是用这两个 API 的,后来因为边缘拖拽缩放在用户的机器上完全没
// 反应,连同"移动"一起换成了纯手动算位移(细节和后续排查过程见
// titlebar.h 顶部注释)。但排查"标题栏拖不动窗口"时用真实日志证实:
// 手动移动路径在这台机器上一直都不可能真正生效(Qt 自己的 pos() 读回来
// 自洽,窗口实际纹丝不动)——这是原生 Wayland 协议的限制,顶层窗口没有
// "客户端指定绝对屏幕坐标"这个操作。换回 startSystemMove() 之后确认
// 移动恢复正常,由此判断当初"边缘缩放没反应"很可能也是同一类环境限制,
// 而不是这两个 API 本身有问题,所以边缘缩放这次也一并换回
// startSystemResize() 优先、手动几何计算兜底(而不是继续认定这对 API
// 在这台机器上完全不可用)。
//
// 缩放的触发区域是窗口四周 kResizeMargin 像素以内——原来是靠给
// MainWindow 自己留一圈没被任何子 widget 占用的裸露像素来接收事件,后来
// 因为这圈裸露区域在视觉上是一圈明显的边框(用户反馈过要去掉),现在
// 改成 0 margins(标题栏/画面/状态栏铺满整个窗口),边缘检测挪到了
// eventFilter() 里全局拦截,不再依赖 MainWindow 自己"露出一块地方"。
class MainWindow : public QWidget
{
    Q_OBJECT

public:
    explicit MainWindow(SpiceClient *client, QWidget *parent = nullptr);

    SpiceView *spiceView() const { return m_spiceView; }
    QLabel *statusLabel() const { return m_statusLabel; }
    QLabel *videoStatusLabel() const { return m_videoStatusLabel; }

    // 同时设置系统级窗口标题(任务栏/Alt-Tab 用得到)和 TitleBar 上显示的
    // 文字——这个 PoC 里两者内容一样,不用调用方分别调两个方法。
    void setWindowTitleText(const QString &text);

public slots:
    void toggleFullscreen();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // 之前这里还有一个 updateEdgeCursor(),鼠标悬停(还没按下)在边缘附近
    // 时把光标换成双向箭头提示"这里能拖"——去掉 0 margins 之后,那块区域
    // 现在被子 widget(标题栏/画面/状态栏,它们各自都显式设置了自己的
    // 光标,见 titlebar.cpp/spiceview.cpp)实际盖着,MainWindow 自己设的
    // 光标不会再显示出来(会被子 widget 自己的光标盖住,不是简单地"漏"过去
    // 就能看见了,道理跟之前排查"标题栏光标卡成双向箭头"那次一样)。要恢复
    // 这个悬停提示,得改成在鼠标当前所在的那个具体子 widget 上临时切换
    // 光标,离开时再切回去,复杂度不小,先舍弃这个纯视觉效果,不影响
    // 实际按下去拖动缩放的功能。
    Qt::Edges edgeAt(const QPoint &pos) const;
    void handleKeyCombo(ActionToolbar::KeyCombo combo);
    void showUsbRedirectDialog();
    void showSharedFolderDialog();
    void takeScreenshot();
    void requestRelativeMouseMode();
    void showOverlayBar();
    void scheduleHideOverlayBar();

    // 之前是 6px——排查"拖动边缘没有效果"时怀疑这个命中区太窄,鼠标很难
    // 刚好落在这条窄带里(尤其是有屏幕缩放的情况下,6 个逻辑像素换算成
    // 实际能命中的物理范围可能更小),放宽到了 10px。
    //
    // 这个值原来同时还被 m_rootLayout->setContentsMargins() 用来给
    // MainWindow 自己留一圈"裸露"的像素(不被任何子 widget 占用),缩放的
    // 命中检测就是靠这圈裸露区域自己收到 mousePressEvent 实现的——代价是
    // 窗口周围会有一圈肉眼可见的边框(用户反馈"窗口有一圈很宽的边,能不能
    // 去掉")。现在改成 0 margins,标题栏/画面/状态栏铺满整个窗口,不再
    // 留任何缝隙;边缘缩放的检测挪到了 eventFilter() 里,在事件送到子
    // widget 之前先判断这次按下/移动/松开的坐标是不是在窗口边缘
    // kResizeMargin 像素以内,是的话直接在过滤器这一层处理掉(优先走
    // QWindow::startSystemResize(),不可用的话退回手动追踪几何变化),
    // 不再依赖 MainWindow 自己"露出一块地方"才能收到事件。
    static constexpr int kResizeMargin = 10;
    // 顶边单独用一个更窄的阈值——顶边这圈感应带跟标题栏是重叠的(标题栏里
    // 最小化/最大化/关闭按钮贴着窗口最顶上,不像左右下三边全是画面/状态栏
    // 这些没有可点击控件的区域),留窄一点能降低"想点按钮结果被当成想拖边缘"
    // 的概率——这也是很多用客户端自绘标题栏(CSD)的桌面应用(比如 GNOME
    // 的头部栏)会采用的同一种取舍。
    static constexpr int kTopResizeMargin = 4;
    static constexpr int kTopHotZone = 4;

    SpiceClient *m_client = nullptr;
    QVBoxLayout *m_rootLayout = nullptr;
    TitleBar *m_titleBar = nullptr;
    SpiceView *m_spiceView = nullptr;
    QWidget *m_statusRow = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_videoStatusLabel = nullptr;
    FullscreenOverlay *m_overlay = nullptr;
    // USB 重定向对话框——非模态、单例,懒创建(第一次点按钮才 new),关闭
    // 之后靠 Qt::WA_DeleteOnClose 自动销毁,QPointer 保证销毁后这里能感知
    // 到、下次点按钮会重新创建,而不是解引用一个悬空指针。
    QPointer<UsbRedirectDialog> m_usbDialog;
    // 目录映射对话框——单例懒创建的规则跟上面 USB 那个一样。
    QPointer<SharedFolderDialog> m_sharedFolderDialog;

    bool m_wasMaximizedBeforeFullscreen = false;
    bool m_overlayHovered = false;
    QTimer *m_overlayHideTimer = nullptr;

    // 手动缩放拖拽的状态——按下时记一份起始几何形状/起始鼠标全局坐标,
    // mouseMoveEvent 里用当前鼠标位置跟起始位置的差值算新的窗口几何。
    Qt::Edges m_resizeEdges;
    QRect m_resizeStartGeometry;
    QPoint m_resizeStartGlobalPos;
};
