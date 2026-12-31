#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QWidget>

class QTimer;
class QLabel;
class QPainter;
class QKeyEvent;
class QFocusEvent;

// RDP/SPICE/VNC(Phase 2-4)共享的渲染 + 输入转发基类——三个协议都是同一种
// 模式：协议库把 framebuffer 更新推过来、存一份 QImage，paintEvent 画出来；
// 鼠标事件本地坐标换算成远端坐标后发协议消息。这套逻辑先在 SPICE 里实现
// 并踩过坑(鼠标位置节流避免协议层 ack 丢弃、显式抓取应对 XWayland 下
// release 事件丢失、滚轮 smooth scroll 累加取整)，抽出来之后 RDP/VNC 直接
// 受益，不用重新踩一遍。
//
// 键盘事件特意没有抽象成通用接口——SPICE/RDP 要的是 PC/AT Set-1 扫描码，
// VNC(RFB)要的是 X11 keysym，不是简单的编码转换关系，硬凑一个通用接口
// 反而两头不讨好，keyPressEvent/keyReleaseEvent 整个交给子类自己实现
// (纯虚)。"相对鼠标模式"是 SPICE 的 server mouse mode 专属概念，RDP/VNC
// 没有对应语义，同样不放在这个基类里，由 SpiceView 自己在其上叠加一层
// (见 cursorOverlayPosition()/isExclusiveGrabActive() 这几个可覆盖点)。
class RemoteDisplayView : public QWidget
{
    Q_OBJECT

public:
    enum class PointerButton { Left, Middle, Right };

    // 画面怎么铺满这个 widget。设置页"远程桌面 · 默认缩放"那一项。
    //   Stretch     自适应窗口——拉伸铺满，不管宽高比（原来唯一的行为）
    //   Actual      1:1——按远端原始像素画，居中，画不下就裁掉
    //   KeepAspect  保持比例——等比缩放到能放下，两边留黑边
    // **三种模式下 paintEvent 和坐标换算必须用同一个矩形**，否则画面和
    // 点击位置会错开，见 frameRect()。
    enum class ScaleMode { Stretch, Actual, KeepAspect };
    // 什么时候进入"键鼠抓取"。设置页"远程桌面 · 键鼠抓取"那一项。
    //   OnFocus         获得焦点即抓取（原来唯一的行为）
    //   FullscreenOnly  仅全屏时——窗口化的时候本地快捷键照常可用
    enum class CaptureMode { OnFocus, FullscreenOnly };

    explicit RemoteDisplayView(QWidget *parent = nullptr);

    // 截屏用，不带本地叠加画的鼠标指针(指针是 paintEvent 里额外画上去的，
    // 不是帧本身的一部分)。
    QImage currentFrame() const { return m_frame; }

    // 窗口失焦等场景下，怀疑本地按键状态可能跟远端不同步了，强制把当前
    // 记着"按下"的每个按键都补发一次 release、释放掉可能还占着的抓取。
    void forceReleaseHeldButtons();

    // ---- 键盘抓取(交互规格"焦点与剪贴板"一节的"键鼠抓取"，但只做键盘
    // 这一半)——注意不是上面 m_mouseGrabbed 那个"按键期间临时抓指针防丢
    // release"的机制，是完全不同的两个概念：这里的"抓取"只影响本地
    // 快捷键的分发路径，不对鼠标做任何系统级抓取(不调用 QWidget::
    // grabMouse())——鼠标事件本来就已经正常转发给远端了，专门再抓一次
    // 鼠标只会带来"指针飞出窗口外"这类新麻烦，没有实际收益。
    //
    // 语义：这个 tab 是否正处于"键盘快捷键全部透传给远端"的状态，获得
    // 焦点自动进入，失去焦点/Ctrl+Alt+Enter/切走这个 tab 都会退出——失焦
    // 自动释放很重要，不然点到详情面板、弹出对话框、切到其它应用这些
    // "widget 已经不再是焦点但状态还留着"的场景会让状态栏的"已抓取"提示
    // 显示过期状态。抓取期间 event() 会拦截 ShortcutOverride，让
    // Ctrl+0/Ctrl+Tab 这类本该是本地快捷键的组合也送进 keyPressEvent
    // 转发给远端(全屏切换那个组合除外，默认 F11、可以在设置页改绑，这个
    // 手柄留在本地，不然真进了全屏就再也没有办法在不断开连接的情况下切
    // 出去)。
    bool isCaptured() const { return m_captured; }
    // SessionWindow 切走这个 tab 时调用——交互规格"切 tab 切走时释放抓取"
    // (失焦释放已经在 focusOutEvent() 里处理了，这个方法是给"tab 被切换
    // 后 widget 可能还没有真的丢失 Qt 焦点"这类边界情况兜底用的，两处都
    // 保留，互不冲突，重复调用是安全的)。
    void releaseCapture();

    // 下面三项都从 QSettings 读默认值，会话建好之后由 SessionView 子类调
    // applyDisplaySettings() 应用；设置页改完对**新建的会话**生效。
    void setScaleMode(ScaleMode mode);
    ScaleMode scaleMode() const { return m_scaleMode; }
    void setCaptureMode(CaptureMode mode) { m_captureMode = mode; }
    CaptureMode captureMode() const { return m_captureMode; }
    // 切走 tab 时暂停画面刷新——连接不断，协议照常收帧，只是不再重绘。
    // 切回来时把期间攒下的最后一帧一次性画出来。
    void setRenderingPaused(bool paused);
    bool renderingPaused() const { return m_renderingPaused; }

    // 按 QSettings 里的当前值把上面几项设一遍。
    void applyDisplaySettings();

    // 悬浮工具条"Ctrl+Alt+Del"按钮用。键盘上的 Ctrl+Alt+Del 永远到不了这里
    // ——Windows 上是系统安全序列，Linux 桌面一般也被会话管理器占着——远端
    // Windows 锁屏界面没有别的办法解锁，所以除了 Ctrl+Alt+End 快捷键还要有
    // 一个按钮。点按钮会把焦点从画面抢到按钮上(进而释放键盘抓取)，发完把
    // 焦点还回来。不支持的协议(VNC)是基类的空实现，调用无害。
    void requestCtrlAltDelete()
    {
        sendCtrlAltDelete();
        setFocus(Qt::OtherFocusReason);
    }
    // 顶层窗口进/出全屏时由 SessionWindow 调——"仅全屏时"这个抓取模式要靠
    // 它才完整（进全屏时焦点可能本来就在这个 widget 上，不会再来 focusIn）。
    void handleWindowFullscreenChanged();

public slots:
    void setFrame(const QImage &frame);
    void setCursorShape(const QImage &image, int hotspotX, int hotspotY);
    void setCursorHidden();
    // 会话失败/断开后贴在画面底部的提示条：原因 + 「重连」「关闭」。跟终端会话
    // 的"会话已结束"条同一个样式(#SessionEndedBar)、同一条交互规格(状态只在
    // tab 标记、状态栏、会话内提示三处表达，不弹全局对话框)。
    // 取代了原来"还没有画面时往黑屏上画一行失败原因"的做法——那条路只在
    // m_frame 为空时画，连上之后再断开根本不显示，画面停在最后一帧，用户
    // 看不出已经断了，也没有重连的入口。
    void showEndedBar(const QString &message);
    void hideEndedBar();

signals:
    void scaleModeChanged(ScaleMode mode);
    void captureChanged(bool captured);
    // 提示条上两个按钮。会话(SpiceSession/VncSession/RdpSession)转发成
    // SessionView::reconnectRequested/closeRequested，重连由 SessionWindow 用
    // 原始 profile 重建会话、换进同一个 tab。
    void reconnectRequested();
    void closeRequested();

protected:
    // ---- 子类必须实现：把本地事件转成协议消息发出去 ----
    virtual void sendPointerPosition(int vmX, int vmY, int buttonMask) = 0;
    virtual void sendButtonPress(PointerButton button, int buttonMask) = 0;
    virtual void sendButtonRelease(PointerButton button, int buttonMask) = 0;
    virtual void sendWheelClick(bool up, int buttonMask) = 0;

    void keyPressEvent(QKeyEvent *event) override = 0;
    void keyReleaseEvent(QKeyEvent *event) override = 0;

    // Tab / Shift+Tab 不参与本地的焦点切换：远程桌面里 Tab 是最常用的键
    // 之一(远程 shell 补全、远程对话框里换控件)，必须原样送给远端。
    //
    // **只在子类的 keyPressEvent 里"不调用 QWidget::keyPressEvent"是挡不住
    // 它的**：Tab 是在 QWidget::event() 里由 focusNextPrevChild() 处理的，
    // 一旦它返回 true，事件就变成一个焦点切换、根本走不到 keyPressEvent
    // (RdpView/SpiceView/VncView 的 keyPressEvent 里都写着"不调用
    // QWidget::keyPressEvent，避免这个按键被本地当成 Tab/快捷键处理掉"，
    // 那句话描述的现象是对的，但那行代码防的是另一回事)。所以要在这一层
    // 堵住：返回 false ="这个键别拿去做焦点切换"，事件就会落到
    // keyPressEvent 里被子类转发出去。
    bool focusNextPrevChild(bool next) override;

    // 子类 keyPressEvent() 开头调用：命中 Ctrl+Alt+Enter(固定组合，交互
    // 规格标了"不开放改键")就切换抓取状态、返回 true(调用方直接 return，
    // 不再往下转发这个按键给远端)。
    bool handleCaptureToggleKey(QKeyEvent *event);
    // 同样在 keyPressEvent() 开头调用：命中 Ctrl+Alt+End 就调用
    // sendCtrlAltDelete()。VNC 没有实现这个虚函数(RFB 没有对应的标准
    // 组合键语义，交互规格这一条本来就只标了 RDP/SPICE)，基类给个空
    // 默认实现，VncView 不用管这件事，调用了也是无害的空操作。
    bool handleCtrlAltDeleteKey(QKeyEvent *event);
    virtual void sendCtrlAltDelete() {}

    bool event(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

    // 指针叠加要画在哪个 widget 本地坐标——默认是本地物理鼠标位置(绝对
    // 指针协议的通用做法：形状来自远端，位置直接用本地鼠标坐标，零延迟)。
    // SPICE 相对鼠标模式下会被 SpiceView 覆盖成服务端推送的位置。
    virtual QPoint cursorOverlayPosition() const;
    virtual bool cursorOverlayVisible() const;
    // 子类是否正维持着一段"持续抓取会话"(比如 SPICE 相对鼠标模式)——是
    // 的话，这里按下/松开按键期间的临时抓取要避让，不跟子类自己的抓取
    // 互相打架、提前释放掉。
    virtual bool isExclusiveGrabActive() const { return false; }
    // 协议专属的画面叠加(比如 SPICE 相对模式的"按 Ctrl+Alt 退出"提示条)，
    // 默认什么都不画。
    virtual void paintOverlay(QPainter &painter) { Q_UNUSED(painter); }

    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

    // widget 本地像素坐标换算成远端画面坐标(按当前帧尺寸/widget 尺寸的
    // 比例缩放，越界会被夹到帧范围内)，反过来也一样。
    QPoint widgetToVmCoords(const QPoint &widgetPos) const;
    QPoint vmToWidgetCoords(const QPoint &vmPos) const;
    // 当前缩放模式下，画面实际占据的 widget 矩形。paintEvent 和两个坐标
    // 换算函数**都**要走它，三处用同一个矩形才不会画面和点击位置错开。
    QRect frameRect() const;

    int currentButtonMask() const { return m_buttonMask; }
    QPoint localMousePos() const { return m_localMousePos; }
    bool mouseInside() const { return m_mouseInside; }
    // 当前是否"有一个远端指针形状被设置成可见"——跟 cursorOverlayVisible()
    // 默认实现里那个 && m_mouseInside 的整体判断不是一回事，子类需要另一套
    // 可见性判断(比如 SPICE 相对模式下不看 mouseInside)时用这个。
    bool cursorShapeVisible() const { return m_cursorVisible; }

private:
    static bool mapQtButton(Qt::MouseButton qtButton, PointerButton *button, int *maskBit);
    void setCaptured(bool captured);

    bool m_captured = false;
    ScaleMode m_scaleMode = ScaleMode::Stretch;
    CaptureMode m_captureMode = CaptureMode::OnFocus;
    bool m_renderingPaused = false;
    // 暂停期间有没有收到过新帧——切回来时决定要不要立刻重绘一次。
    bool m_framePendingWhilePaused = false;

    QImage m_frame;
    QWidget *m_endedBar = nullptr;
    QLabel *m_endedLabel = nullptr;

    QImage m_cursorImage;
    QPoint m_cursorHotspot;
    bool m_cursorVisible = false;
    QPoint m_localMousePos;
    bool m_mouseInside = false;

    // 约定：bit0=左键、bit1=中键、bit2=右键——正好跟 SPICE 协议自己的
    // SPICE_MOUSE_BUTTON_MASK_* 取值一致，SpiceView 不需要再做一次转换；
    // RDP/VNC 的子类实现里按各自协议的位定义翻译。
    int m_buttonMask = 0;

    // 见 mouseMoveEvent() 的注释：协议层通常对位置更新的发送频率有隐含的
    // 流控(比如 SPICE 的 motion ack 窗口)，发送太快会被直接丢弃，这里按
    // 固定间隔节流，不影响本地指针叠加的跟手感(那部分不走这个节流)。
    QElapsedTimer m_positionThrottle;
    static constexpr int kPositionThrottleMs = 20;

    // 滚轮累加量，单位跟 QWheelEvent::angleDelta() 一致(1/8 度，一格实体
    // 滚轮通常是 120)。协议没有连续滚动量的概念，被建模成离散的"点击"，
    // 触控板等设备的 smooth scroll 会连续触发很多次小 delta，攒够一整格
    // 才真正发一次，不能每次都独立取整(那样大量不足一格的滚动会被舍弃)。
    int m_wheelAccumY = 0;
    static constexpr int kWheelStep = 120;

    // 显式抓取：按键期间抓住指针，保证 release 一定送达这个 widget(不依赖
    // 窗口系统的隐式抓取，那在某些合成器/XWayland 环境下不可靠)。
    bool m_mouseGrabbed = false;
    // 看门狗：显式抓取一旦卡死不释放，会让应用里其它 widget 的鼠标操作
    // 全部失灵，比隐式抓取偶尔丢一次 release 严重得多。只要还在收到新的
    // 鼠标事件就说明抓取本身运作正常，每次都重新拨表；真的连续这么久没
    // 收到任何后续事件，才认定 release 大概率丢了，强制清理。
    QTimer *m_grabWatchdog = nullptr;
    static constexpr int kGrabWatchdogMs = 15000;
};
