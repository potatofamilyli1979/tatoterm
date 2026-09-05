#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QWidget>

class SpiceClient;
class QWheelEvent;
class QTimer;

// 这个 widget 现在做两件事:1) 画 VideoClient 解码出来的画面(见
// setVideoFrame);2) 捕获键鼠事件转发给 SpiceClient——这正是整个架构里
// 反复强调的"同一个窗口,不割裂"的落地点:画面和输入捕获是同一个 widget,
// 不是两个进程/两个窗口拼出来的。
//
// 坐标换算是这里的一个关键细节:widget 的像素尺寸(取决于窗口大小)跟
// 虚拟机实际桌面分辨率(取决于 VideoClient 解码出来的帧的宽高)通常不是
// 一回事——画面是拉伸/缩放绘制到 widget 里的(见 paintEvent),所以鼠标
// 事件的坐标必须先按"帧尺寸 / widget 尺寸"的比例换算成虚拟机侧的坐标,
// 再发给 SPICE,否则窗口大小一旦跟虚拟机分辨率不一致,鼠标点哪都会跟画面
// 对不上。这一版之前(没有画面的时候)这个问题是隐藏的,现在接上画面之后
// 必须处理。
class SpiceView : public QWidget
{
    Q_OBJECT

public:
    explicit SpiceView(SpiceClient *client, QWidget *parent = nullptr);

public slots:
    // 收到 VideoClient::frameReady 信号时调用,存下这一帧并触发重绘。
    void setVideoFrame(const QImage &frame);

    // 收到 SpiceClient::cursorShapeChanged/cursorHidden 信号时调用——注意
    // 这两个只带"形状"(图案+热点),不带位置。位置是这个 widget 自己在
    // mouseMoveEvent 里已经在追踪的本地坐标,画的时候两者合成,不是分别
    // 独立的两条状态。详见 spiceclient.h 里 cursorShapeChanged 的注释,
    // 这是绝对/client 鼠标模式下的协议行为决定的,不是随便这么设计的。
    void setCursorShape(const QImage &image, int hotspotX, int hotspotY);
    void setCursorHidden();

    // 收到 SpiceClient::cursorPositionChanged 时调用——只有相对鼠标模式下
    // 才会真的收到这个信号(见 SpiceClient 里对应信号的注释),vmX/vmY 是
    // 虚拟机画面像素坐标,要按跟 widgetToVmCoords() 相反的比例换算成 widget
    // 坐标才能拿来画指针叠加。
    void setCursorPosition(int vmX, int vmY);

    // 收到 SpiceClient::mouseModeChanged 时调用——真正驱动本地鼠标抓取/
    // 相对位移逻辑切换的地方,不要在请求切换(SpiceClient::requestMouseMode)
    // 那一刻就自己假设已经生效,必须等服务端这边确认过的信号回来。
    //
    // 实测抓到的真实日志证实了"抖动/提示闪烁"的根因跟这个 widget 内部的
    // 抓取/warp 逻辑完全无关:用户只点了一次工具栏按钮,期间完全没有移动
    // 鼠标,这个方法却在几秒内被连续调用了 500 多次,relative 参数
    // true/false 严格交替——而这个 PoC 里唯一两处会调用
    // SpiceClient::requestMouseMode() 的地方(工具栏按钮点击、Ctrl+Alt 退出
    // 手势)都各自只在用户真实操作时调用一次,日志里也确实只在最后 Ctrl+Alt
    // 生效那一次才停下来。也就是说服务端/虚拟机那一侧的 mouse-mode 状态在
    // 我们完全没有再发过任何请求的情况下,自己以远超人类操作速度的频率来回
    // 翻——大概率是虚拟机里同时存在一个会自动重新申明"支持绝对定位"的设备
    // (典型是 usb-tablet 或者 spice-vdagent),跟我们请求的相对模式在服务端
    // 打架,不是这个客户端能单方面修好的协议行为。
    //
    // 这里没法阻止服务端来回翻,但可以避免每一次翻转都原样照做一次完整的
    // grabMouse()/releaseMouse()/warp/badge 开关——那正是"指针自己抖"和
    // "提示信息肉眼可见地闪烁"的直接表现,而且高频的抓取/释放本身还会
    // 挤占事件循环,导致 Ctrl+Alt 这类按键事件迟迟排不上处理(用户反馈"必须
    // 非常快速反复按"才能生效,吻合这个解释)。做法是把这个方法拆成"收到
    // 信号"和"真正执行切换动作"两层,收到信号只记下最新目标值,真正执行
    // 动作的频率被 m_modeDebounceTimer 限制在 kModeDebounceMs 一次——服务端
    // 每秒来回翻上百次的这种极端情况下,本地实际的抓取/释放/重绘节奏会被
    // 摁到人眼看不出明显闪烁、也不会持续挤占事件循环的范围,直到服务端那边
    // 真的把这种反复申明打绝对模式的行为处理掉(比如从虚拟机配置里去掉
    // usb-tablet)之前,这是客户端这一层能做的最大缓解。
    void setRelativeMouseMode(bool relative);

    // 截屏用:拿当前正在显示的这一帧(不带本地叠加画的鼠标指针——指针是
    // paintEvent 里额外画上去的,不是 m_frame 本身的一部分,截图只要虚拟机
    // 画面本身,不应该把这个 widget 自己合成的指针也保存进去)。还没收到
    // 任何帧时返回一个 null QImage,调用方(MainWindow::takeScreenshot())
    // 需要自己判断并提示用户。
    QImage currentFrame() const { return m_frame; }

    // 兜底用:如果外部(目前是 MainWindow,窗口失去激活状态时)怀疑鼠标
    // 按键状态可能跟虚拟机那边不同步了(该 release 的没 release),调这个
    // 方法把当前记录着"按下"的每个按键都强制补发一次 release,并把本地
    // 状态清零。见 .cpp 里的实现注释。
    void forceReleaseHeldButtons();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void enterEvent(QEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    int currentButtonMask() const;
    // 把 widget 本地像素坐标(比如鼠标事件的 event->pos())换算成虚拟机侧
    // 的绝对坐标——按当前已收到的视频帧尺寸和 widget 尺寸的比例缩放;还
    // 没收到任何帧的时候(m_frame 是 null)原样返回,不做换算。
    QPoint widgetToVmCoords(const QPoint &widgetPos) const;
    // 反过来:虚拟机画面像素坐标换算成 widget 本地坐标——相对鼠标模式下
    // 服务端推过来的 cursor-move 坐标是虚拟机侧坐标系,要换算成 widget
    // 坐标才能拿来画本地叠加指针,用的是跟 widgetToVmCoords() 相同比例的
    // 倒数,不做额外的边界夹取(纯粹用来画指针,越界一点点画出去也无所谓,
    // 不像发协议消息给虚拟机那样需要严格夹在合法范围内)。
    QPoint vmToWidgetCoords(const QPoint &vmPos) const;
    // setRelativeMouseMode() 里真正执行一次模式切换动作的部分(grabMouse()/
    // releaseMouse()/warp/焦点/badge)——见 setRelativeMouseMode() 的注释,
    // 这部分被拆出来是为了能被 m_modeDebounceTimer 限速调用,而不是每次
    // 收到服务端的 mouseModeChanged 信号都执行一次。
    void applyRelativeMouseMode(bool relative);

    SpiceClient *m_client = nullptr;
    int m_buttonMask = 0;
    QImage m_frame;

    // 本地指针叠加渲染用的状态——注意这里全部是"widget 本地像素坐标"体系,
    // 跟 widgetToVmCoords() 换算出来发给虚拟机的坐标是两码事,不要混用:
    // 发给虚拟机的坐标要按视频帧尺寸缩放,但画在屏幕上的指针必须紧贴物理
    // 鼠标当前的本地位置,不经过任何缩放换算,这样才能做到跟物理鼠标
    // 完全同步(不用等视频帧、不用等网络往返)。
    QImage m_cursorImage;
    QPoint m_cursorHotspot;
    bool m_cursorVisible = false;
    QPoint m_localMousePos;
    bool m_mouseInside = false;

    // 拖拽时给 sendMousePosition() 限速用的计时器——查了 spice-gtk 0.42
    // 的源码(src/channel-inputs.c)才发现,spice_inputs_channel_position()
    // 内部是有流控的:每发一条 position/motion 消息,channel 私有状态里的
    // motion_count 就 +1,虚拟机那边处理完会回一条 MOUSE_MOTION_ACK,
    // 每收到一条 ack,motion_count 就 -= SPICE_INPUT_MOTION_ACK_BUNCH
    // (查 /usr/include/spice-1/spice/protocol.h,这个值固定是 4)。如果
    // motion_count >= SPICE_INPUT_MOTION_ACK_BUNCH*2(也就是 8),后续的
    // spice_inputs_channel_position() 调用会被直接静默丢弃(源码里明确
    // 写的 "over SPICE_INPUT_MOTION_ACK_BUNCH * 2, dropping"),没有任何
    // 报错或提示。之前这里是每个 mouseMoveEvent 都直接发一次
    // sendMousePosition(),而一次真实的拖拽会在几秒内触发几百次
    // mouseMoveEvent——这个频率远超网络一次往返能确认掉的 ack 数量,
    // 意味着一次拖拽里绝大多数中间位置更新其实根本没发出去,虚拟机侧
    // 看到的位置轨迹是严重跳变、不连续的。怀疑这正是"虚拟机里拖动后
    // 释放状态没同步"这类问题的一个来源:位置更新大量丢失、跳变到跟
    // 松开时上报的最终坐标对不上,可能导致虚拟机侧应用/系统自己的拖拽
    // 手势识别逻辑处于一种没有正常收尾的中间状态。加这个节流之后,
    // sendMousePosition() 最多每 kPositionThrottleMs 毫秒真正发送一次,
    // 把发送频率主动摁到 ack 窗口能跟上的范围内,不再依赖"反正会丢,丢了
    // 也无所谓"这种默认行为。
    QElapsedTimer m_positionThrottle;
    static constexpr int kPositionThrottleMs = 20;

    // 滚轮累加量,单位跟 QWheelEvent::angleDelta() 一致(1/8 度)。SPICE
    // 协议没有连续滚动量的概念,滚轮被建模成"按一下就立刻松开"的两个虚拟
    // 按键(SPICE_MOUSE_BUTTON_UP/DOWN),一次真实的整格滚动通常是 120。
    // 触控板等设备的 smooth scroll 会连续触发很多次 delta 很小的
    // wheelEvent,所以要累加起来,凑够一整格才真正发一次,不能每次
    // wheelEvent 都直接各自独立取整(那样大量小于一格的滚动会直接被
    // 舍弃成 0,表现为"滚轮几乎没反应")。见 spiceview.cpp wheelEvent()
    // 的实现注释,对照的是 spice-gtk 0.42 src/spice-widget.c 的
    // scroll_event() 里 GDK_SCROLL_SMOOTH 分支的同一种累加写法。
    int m_wheelAccumY = 0;
    static constexpr int kWheelStep = 120;

    // 显式鼠标抓取:排查"虚拟机里拖动松开后仍是按下状态"这个问题一直没有
    // 在协议层面找到确凿证据(press/release 事件本身在 Qt 侧严格配对、
    // SPICE 消息发送调用也确认无误),用户自己也提到是在 XWayland 环境下
    // 复现。转而怀疑问题出在更底层:Qt 默认的"隐式抓取"(widget 收到
    // mousePressEvent 之后,后续 move/release 事件按惯例应该继续送给它,
    // 不管指针是否移出了它的范围)这套行为依赖窗口系统/合成器配合,在
    // XWayland 这种"应用本身是 X11 客户端,但显示服务器其实是 Wayland
    // 合成器套了一层转换"的环境下,不能保证跟原生 X11 完全一致——一旦这层
    // 隐式抓取在某些时机被打断(比如指针短暂经过其它顶层窗口/合成器自己的
    // 装饰),对应的 mouseReleaseEvent 就可能根本没有送到这个 widget,
    // m_buttonMask 就会永远停在"按下"状态,虚拟机那边自然也就永远收不到
    // release。这里改用 QWidget::grabMouse()/releaseMouse()——这是 Qt
    // 提供的"显式抓取"API,底层在 X11/XWayland 上对应 XGrabPointer,是
    // 由应用主动向窗口系统申请的、系统级别强制保证的抓取,不依赖"隐式"这套
    // 惯例行为,理论上比隐式抓取更能保证 release 一定送达。第一个按键按下时
    // 抓取,最后一个按键松开时释放,期间嵌套按下多个按键不重复抓取/提前释放。
    bool m_mouseGrabbed = false;

    // 抓取看门狗:上面这套显式抓取本身也依赖"press 之后迟早会收到匹配的
    // release"这个假设——但这整套机制存在的原因,本来就是怀疑 release
    // 事件的送达不总是可靠。如果这个假设万一不成立(release 真的丢了,
    // 不管是 XWayland 那层的问题,还是别的原因),显式抓取会比之前的隐式
    // 抓取严重得多:之前顶多是虚拟机那边以为某个键还按着;现在因为
    // grabMouse() 是整个应用级别的抓取,一旦卡死不释放,会导致这个应用
    // 里*任何*其它 widget(标题栏拖动、按钮点击……)都收不到鼠标事件,
    // 表现为整个窗口的鼠标操作全部失灵,比原来的问题更严重。这里加一个
    // 兜底的看门狗定时器:只要 SpiceView 还处于"按键按下、抓取中"的状态,
    // 每次收到新的鼠标事件(说明抓取本身还在正常工作、只是可能没等到那个
    // release)就重新拨一次这个定时器;真的连续 kGrabWatchdogMs 毫秒
    // 都没有任何后续事件到达(不是"拖拽持续了这么久"——拖拽过程中鼠标一直
    // 在动,每次移动都会拨一次,不会误触发正常的慢速长拖拽),就认定
    // release 大概率是真的丢了,调 forceReleaseHeldButtons() 强制清掉状态、
    // 释放抓取,把"卡死到进程重启才能恢复"降级成"最多卡 kGrabWatchdogMs
    // 毫秒后自愈"。15 秒是刻意留得比较宽松的值,不会误伤任何正常的人类
    // 拖拽操作。
    QTimer *m_grabWatchdog = nullptr;
    static constexpr int kGrabWatchdogMs = 15000;

    // 相对鼠标模式(SPICE_MOUSE_MODE_SERVER)相关状态——跟上面
    // m_mouseGrabbed(按键拖拽期间的临时抓取,松开最后一个按键就释放)是
    // 两套独立的抓取,详见 setRelativeMouseMode() 的实现注释,不要混用。
    bool m_relativeMode = false;
    // 相对模式下服务端推过来的指针位置(虚拟机画面坐标系),配合
    // vmToWidgetCoords() 换算成 widget 坐标画叠加指针——跟绝对模式下
    // "指针位置=本地鼠标位置"是两套完全不同的坐标来源,不能共用
    // m_localMousePos(相对模式下指针一直被强制挪回窗口中心附近,
    // m_localMousePos 在这个模式下已经不代表"指针该画在哪"了)。
    QPoint m_relativeCursorVmPos;
    // 相对模式下,mouseMoveEvent 里上一次事件的本地坐标——用来算"这次
    // 移动了多少"(dx/dy = 这次坐标 - 上一次坐标),不再靠"跟窗口中心点的
    // 差值"来判断,详见 mouseMoveEvent() 里这次改动的完整注释。
    QPoint m_relativeLastPos;

    // 给 setRelativeMouseMode() 限速用——见它自己的实现注释:实测日志证实
    // 服务端有可能在客户端完全没有再发任何请求的情况下,以远超人类操作
    // 速度反复来回翻转 mouse-mode,这里不改变服务端行为,只是不让本地的
    // grabMouse()/releaseMouse()/warp/badge 开关照单全收地跟着一起狂翻。
    // m_pendingRelativeMode 记的是"最新一次收到的目标值"(可能还没真正
    // 应用),m_modeDebounceTimer 到期时才会跟 m_relativeMode 比较、不一样
    // 就真正应用一次并重新计时。
    QTimer *m_modeDebounceTimer = nullptr;
    bool m_pendingRelativeMode = false;
    static constexpr int kModeDebounceMs = 200;
};
