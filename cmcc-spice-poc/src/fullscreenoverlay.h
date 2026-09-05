#pragma once

#include <QWidget>

#include "actiontoolbar.h"

class QTimer;

// FullscreenOverlay:全屏状态下,标题栏整个隐藏(要不然就不叫全屏了),但
// 发送按键/USB重定向/目录映射/退出全屏这几个功能还是要有入口——做成一条
// 悬浮在屏幕顶部居中、默认隐藏、鼠标挪到屏幕最上沿附近才 slide down 出现
// 的工具条,这是大多数全屏视频/远程桌面类应用(包括 virt-viewer 自己)的
// 标准做法。
//
// 这是 MainWindow 的一个子 widget,平时(非全屏)不可见,进入全屏时才
// show() 出来并放到正确的位置。显示/隐藏的触发逻辑(鼠标是否靠近顶部)
// 由 MainWindow 统一用一个全局事件过滤器判断——原因是普通的
// QWidget::mouseMoveEvent 只有鼠标真的移动到"这个 widget 自己的区域" 才
// 会收到事件,而这里需要的是"不管鼠标在窗口里哪个子 widget 上面,只要
// y 坐标够靠近顶端就要显示",这已经不是单个 widget 自己能判断的范围了,
// 所以判断逻辑放在 MainWindow,这个类只负责"以及自己被 show()/hide() 之后
// 摆在正确位置、以及自己内部鼠标还留在工具条本体上时不要被外部计时器关掉"。
class FullscreenOverlay : public QWidget
{
    Q_OBJECT

public:
    explicit FullscreenOverlay(QWidget *parent = nullptr);

    ActionToolbar *toolbar() const { return m_toolbar; }

    // 重新贴到父 widget 顶部居中——父 widget resize 的时候 MainWindow 会
    // 调用这个方法重新摆放一次。
    void repositionInParent();

signals:
    // 鼠标进入/离开工具条本体——MainWindow 拿这个信号跟"鼠标是否靠近屏幕
    // 顶端"的判断结果做或运算,避免鼠标已经移到工具条上、但因为不再处于
    // "顶端热区"里而被意外收起。
    void hoverStateChanged(bool hovered);

protected:
    void enterEvent(QEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    ActionToolbar *m_toolbar = nullptr;
};
