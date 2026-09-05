#include "spiceview.h"
#include "spiceclient.h"

#include <QColor>
#include <QCursor>
#include <QDebug>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QTimer>
#include <QWheelEvent>

#include <cstdlib>

#include <spice/enums.h>

SpiceView::SpiceView(SpiceClient *client, QWidget *parent)
    : QWidget(parent), m_client(client)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_NoSystemBackground);
    setMinimumSize(320, 240);
    // 本地(本机操作系统)的箭头指针本来就会悬停在这个 widget 上方——如果
    // 不隐藏掉,会跟我们自己在 paintEvent 里叠加画的那份虚拟机指针重叠,
    // 看起来像两个指针。这里直接把 widget 自身的系统光标设成空白,只保留
    // 我们自己画的这一份。代价:虚拟机指针真的是"系统默认箭头"这种没有
    // 自定义位图的状态时(见 setCursorHidden 的触发条件),现在会表现成
    // "看不到任何指针",而不是回退成一个箭头——这是一个已知的、可以接受的
    // 简化,不是 bug,后面要做得更精细的话可以在那个状态下换回
    // Qt::ArrowCursor 而不是完全不画。
    setCursor(Qt::BlankCursor);

    // 见 spiceview.h 里 m_grabWatchdog 的注释:显式抓取(grabMouse())一旦
    // 卡死不释放,会让整个应用的鼠标操作全部失灵(标题栏拖不动窗口就是
    // 典型症状),比之前"隐式抓取偶尔丢一次 release"严重得多。这个定时器
    // 平时不跑(单次触发,按下时才会被 (重新) 拨动),超时回调直接复用
    // forceReleaseHeldButtons() 已经写好的清理逻辑。
    m_grabWatchdog = new QTimer(this);
    m_grabWatchdog->setSingleShot(true);
    connect(m_grabWatchdog, &QTimer::timeout, this, &SpiceView::forceReleaseHeldButtons);

    // 见 spiceview.h 里 setRelativeMouseMode()/m_modeDebounceTimer 的注释:
    // 限制"真正执行一次模式切换动作"的频率,不管服务端那边的 mouse-mode
    // 通知来得多频繁。定时器到期时检查当前悬挂的目标值(m_pendingRelativeMode)
    // 跟已经生效的状态(m_relativeMode)是否还不一致——服务端如果已经不再
    // 疯狂来回翻了,这里多半啥也不用做;如果还在翻,就应用最新这一个值,
    // 然后重新计时,把下一次真正生效的动作至少推迟到 kModeDebounceMs 之后。
    m_modeDebounceTimer = new QTimer(this);
    m_modeDebounceTimer->setSingleShot(true);
    connect(m_modeDebounceTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingRelativeMode != m_relativeMode) {
            applyRelativeMouseMode(m_pendingRelativeMode);
            m_modeDebounceTimer->start(kModeDebounceMs);
        }
    });
}

void SpiceView::focusInEvent(QFocusEvent *event)
{
    QWidget::focusInEvent(event);
}

int SpiceView::currentButtonMask() const
{
    return m_buttonMask;
}

void SpiceView::setVideoFrame(const QImage &frame)
{
    m_frame = frame;
    update();
}

void SpiceView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    if (m_frame.isNull()) {
        painter.fillRect(rect(), Qt::black);
        return;
    }
    // 直接拉伸铺满整个 widget——跟 widgetToVmCoords() 里鼠标坐标换算用的
    // 是同一套"widget 尺寸 vs 帧尺寸"比例关系,两边必须保持一致,不然
    // 画面和点击位置会对不上。这一版先不保持宽高比(留黑边),够联调用;
    // 后面要做的话在这里按比例算一个居中的目标矩形,同时
    // widgetToVmCoords() 也要相应地减去黑边偏移量。
    painter.drawImage(rect(), m_frame);

    // 鼠标指针叠加:直接画在 widget 本地坐标系里的物理鼠标当前位置,不做
    // 任何跟视频帧尺寸相关的缩放——虚拟机侧(host_recorder)之前试过把
    // 指针烘到视频像素里再传过来,结果因为 client/绝对鼠标模式下协议根本
    // 不推送指针位置(cursor-move 不会触发),指针只能卡死在收到的最后一个
    // (其实是初始默认)坐标上。改成这样之后,指针的"图案"来自虚拟机
    // (通过 SpiceClient::cursorShapeChanged),但"位置"完全由本地窗口系统
    // 决定,跟真实物理鼠标零延迟同步,这也是官方 spice-gtk 控件在这个鼠标
    // 模式下的做法(见 src/spice-widget.c 的 cursor_set()/update_mouse_cursor())。
    if (m_cursorVisible && !m_cursorImage.isNull()) {
        if (m_relativeMode) {
            // 相对模式下指针位置来自服务端推送(见 setCursorPosition()),
            // 不是本地物理鼠标坐标——本地指针这时候一直被强制挪在窗口
            // 中心附近,画出来的必须是虚拟机汇报的那个位置,不然指针叠加
            // 会跟虚拟机里实际看到的指针完全对不上。这里不判断
            // m_mouseInside:相对模式下鼠标已经被这个 widget 独占抓取,
            // "指针是否还在 widget 范围内"这个概念本来就不适用了。
            painter.drawImage(vmToWidgetCoords(m_relativeCursorVmPos) - m_cursorHotspot,
                               m_cursorImage);
        } else if (m_mouseInside) {
            painter.drawImage(m_localMousePos - m_cursorHotspot, m_cursorImage);
        }
    }

    if (m_relativeMode) {
        // 相对模式下本地指针一直被抓取在这个窗口里,退出方式(Ctrl+Alt)
        // 不容易被第一次用的人猜到,加个简单的文字提示——跟工具栏按钮那种
        // 一次性点击操作不一样,这个提示需要一直挂着,直到真的退出相对
        // 模式,所以放在 paintEvent 里跟着每一帧一起画,不用单独再管一个
        // widget 的生命周期。
        painter.setPen(Qt::white);
        painter.setBrush(QColor(0, 0, 0, 160));
        const QString hint = QStringLiteral("相对鼠标模式 · 按 Ctrl+Alt 退出");
        const QRect textRect = painter.fontMetrics().boundingRect(hint).adjusted(-8, -4, 8, 4);
        QRect badgeRect = textRect;
        badgeRect.moveTopLeft(QPoint(8, 8));
        painter.drawRect(badgeRect);
        painter.drawText(badgeRect, Qt::AlignCenter, hint);
    }
}

QPoint SpiceView::widgetToVmCoords(const QPoint &widgetPos) const
{
    if (m_frame.isNull() || width() <= 0 || height() <= 0) {
        return widgetPos;
    }
    const double sx = static_cast<double>(m_frame.width()) / width();
    const double sy = static_cast<double>(m_frame.height()) / height();
    QPoint scaled(static_cast<int>(widgetPos.x() * sx), static_cast<int>(widgetPos.y() * sy));

    // 夹到合法范围内——这是对照 spice-gtk 0.42 参考实现(src/spice-widget.c
    // 的 motion_event()/button_event())才补上的一处行为差异。参考实现在
    // client/绝对鼠标模式下,只有坐标落在 [0, area.width) x [0, area.height)
    // 范围内才会转发 position/按键事件,超出范围一律不发。原因是 Qt(以及
    // 早年 X11)默认的隐式抓取(implicit grab)行为:鼠标在这个 widget 上
    // 按下之后,即使指针移出了 widget 的可见范围(比如拖到了标题栏、状态栏、
    // 甚至窗口外面),mousePress 之后的 move/release 事件依然会照常送到这个
    // widget——widgetPos 完全可能是负数或者远超 width()/height()。之前这里
    // 是直接线性缩放不做任何限制,意味着这种情况下会把一个越界(甚至是负数)
    // 的绝对坐标发给虚拟机。跟参考实现不同的是:我们不学它"越界就完全不发
    // 这次事件"(那是配合它自己主动放弃隐式抓取、支持跨窗口拖拽的设计,不
    // 适合我们单窗口场景,而且一旦按下时的抓取被我们自己放弃,反而可能真的
    // 丢失后续的 release,重新引入"虚拟机里按键没释放"这个问题)。而是保留
    // Qt 隐式抓取带来的"press/release 一定配对"这个优势,只夹住发送的坐标
    // 值,不越界发送,但事件(尤其是 release)始终照常转发。
    scaled.setX(qBound(0, scaled.x(), m_frame.width() - 1));
    scaled.setY(qBound(0, scaled.y(), m_frame.height() - 1));
    return scaled;
}

QPoint SpiceView::vmToWidgetCoords(const QPoint &vmPos) const
{
    if (m_frame.isNull() || m_frame.width() <= 0 || m_frame.height() <= 0) {
        return vmPos;
    }
    const double sx = static_cast<double>(width()) / m_frame.width();
    const double sy = static_cast<double>(height()) / m_frame.height();
    return QPoint(static_cast<int>(vmPos.x() * sx), static_cast<int>(vmPos.y() * sy));
}

void SpiceView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_relativeMode) {
        // 相对模式下完全是另一套逻辑,跟下面绝对模式那套(本地坐标直接
        // 换算发送、指针叠加画在本地坐标)不共用——见 spiceview.h 里
        // m_relativeMode 的注释。
        //
        // 这是这套逻辑的第二次返工,记录一下前因后果,免得以后又绕回同一个
        // 坑里:第一版用"只吞一次"的标记位过滤 QCursor::setPos() 挪回中心
        // 造成的回声事件,事件顺序/数量对不上导致自激震荡;改成按"坐标是否
        // 落在中心点 1px 以内"来判断回声之后,理论上不再依赖顺序——但这一版
        // 仍然有一个更根本的隐藏假设:每次 sendMouseMotion() 算的 dx/dy,都是
        // 拿事件坐标去减一个"我们认为窗口应该在"的固定点(center),而不是
        // 减"上一次事件实际报告的坐标"。这个假设只有在 QCursor::setPos() 真的
        // 每次都成功把指针精确挪回 center 时才成立——用户反馈这一版修复之后
        // 抖动/提示闪烁"问题依旧",而 X11/XWayland 下 warp 请求是否总能立刻
        // 生效并不保证(合成器可能延迟处理、丢弃,或者受当前抓取状态影响)。
        // 一旦某次 warp 没有真正把指针挪到 center,后续每一次事件算出来的
        // dx/dy 都会带着这个"没挪成功"的偏移量,表现出来就是指针总在预期
        // 方向之外多跑一截、又被拉回来——跟真正的抖动症状一致,而且我们
        // 自己完全没有办法从"回声按坐标过滤"这一层面判断出 warp 到底成功
        // 没有。
        //
        // 现在换一种不依赖 warp 是否生效的算法:直接跟踪"上一次事件的真实
        // 坐标"(m_relativeLastPos),每次 dx/dy 都是"这次坐标 - 上一次坐标"
        // ——不管 warp 有没有真的把指针挪回中心,这个差值永远反映的是两次
        // 真实事件之间指针到底移动了多少,不会因为 warp 失败而累积误差,
        // 顶多某一次 warp 恰好失败时,下一次算出来的 dx/dy 会把"没挪回去的
        // 那一截"也算进去一次,不会像之前那样自激放大或者持续偏移。
        // QCursor::setPos() 因此也不再需要每次移动都调用——只在指针快要跑到
        // widget 边缘(留够继续移动的空间)时才挪回中心一次,顺带把
        // m_relativeLastPos 乐观地重置成 center(即使这次 warp 没生效,也只
        // 影响紧接着这一次的 dx/dy,不会累积)。warp 频率从"每次移动都触发"
        // 降到"只有靠近边缘才触发",附带效果是回声事件、以及后面提到的
        // 服务端指针位置回推(setCursorPosition→update())的触发频率也一并
        // 大幅降低,这跟"提示信息一直在闪烁"很可能也有关系:后者本质是这个
        // widget 在相对模式下的整帧重绘频率(见 paintEvent()——每次
        // setCursorPosition() 都会 update() 整个 widget,包括重新
        // drawImage() 一遍视频帧)被指针位移事件的频率带得远高于视频本身
        // 的帧率,不是单纯的"逻辑判断错了"的问题。
        const QPoint pos = event->pos();
        const int dx = pos.x() - m_relativeLastPos.x();
        const int dy = pos.y() - m_relativeLastPos.y();
        m_relativeLastPos = pos;
        if ((dx != 0 || dy != 0) && m_client) {
            m_client->sendMouseMotion(dx, dy, currentButtonMask());
        }
        // 诊断日志:这一版换了算法之后用户反馈抖动/闪烁依旧,单靠继续在这个
        // 沙盒里改代码已经没法验证到底改对了没有——这里先不再猜下一个"可能
        // 的根因",而是把每一次相对模式下 mouseMoveEvent 实际算出来的
        // dx/dy、事件序号都打出来,配合下面 setRelativeMouseMode() 和
        // keyPressEvent() 里新加的日志,只要用户跑几秒钟抖动复现时的
        // 完整日志发回来,就能直接看出:1)dx/dy 是不是真的在来回小幅摆动
        // (说明是本地指针输入本身在抖,不是我们判断逻辑的问题);2)
        // setRelativeMouseMode() 是不是在真实用户没有操作的情况下被反复
        // 调用、m_relativeMode 是不是在自己 true/false 来回翻(如果是,说明
        // 根因根本不在这个方法里,而是虚拟机侧 mouse-mode 状态本身在来回
        // 变,提示闪烁是因为 m_relativeMode 真的在闪,不是重绘问题)。故意
        // 不加节流——只需要用户截一小段(2~3 秒)抖动发生时的日志,不是要
        // 长期挂着跑。
        static quint64 s_moveSeq = 0;
        qDebug() << "[spiceview][relmode] move#" << ++s_moveSeq << "pos=" << pos << "dx=" << dx
                 << "dy=" << dy << "lastPos(after)=" << m_relativeLastPos;
        // 边距:留够 kRelativeEdgeMargin 像素,指针快跑到 widget 边缘时才
        // warp 回中心,避免真的顶到物理屏幕边界之后没法继续朝那个方向移动
        // (相对模式下本地指针的绝对位置本身没有意义,只是借用它的移动量,
        // 但它仍然是个真实的、会被限制在屏幕范围内的 OS 指针)。
        static constexpr int kRelativeEdgeMargin = 50;
        const QRect r = rect();
        if (pos.x() < kRelativeEdgeMargin || pos.x() > r.width() - kRelativeEdgeMargin ||
            pos.y() < kRelativeEdgeMargin || pos.y() > r.height() - kRelativeEdgeMargin) {
            const QPoint center = r.center();
            QCursor::setPos(mapToGlobal(center));
            m_relativeLastPos = center;
            qDebug() << "[spiceview][relmode] move#" << s_moveSeq
                     << "触发靠边 warp,挪回 center=" << center;
        }
        QWidget::mouseMoveEvent(event);
        return;
    }

    // 先存本地坐标、马上触发重绘——指针叠加渲染完全依赖这个,不等下一帧
    // 视频到达才刷新,否则指针跟手感会明显卡顿(视频只有 30fps,鼠标移动
    // 频率通常高得多)。
    m_localMousePos = event->pos();
    if (m_cursorVisible) {
        update();
    }

    if (currentButtonMask() != 0) {
        // 见 spiceview.h 里 m_grabWatchdog 的注释——只要还在收到 move
        // 事件,就说明抓取和事件分发本身运作正常,不是"卡死了",重新拨表
        // 避免正常的长时间慢速拖拽被误判成"release 丢了"。
        m_grabWatchdog->start(kGrabWatchdogMs);
    }

    if (m_client) {
        const QPoint vmPos = widgetToVmCoords(event->pos());
        // 限速:见 spiceview.h 里 m_positionThrottle 的注释——
        // spice_inputs_channel_position() 内部有基于 ack 的流控,发送
        // 频率一旦超过虚拟机确认(ack)的速度,后续调用会被库自己静默
        // 丢弃。之前这里没有任何节流,一次真实拖拽(几百个
        // mouseMoveEvent)绝大多数 position 更新其实根本没发出去。这里
        // 用 QElapsedTimer 把真正调用 sendMousePosition() 的频率摁到
        // kPositionThrottleMs 一次,发不出去的那部分直接跳过,不占用
        // ack 窗口——注意本地的指针叠加渲染(上面的 update())不受这个
        // 限制,画面跟手感不会因为这个节流变卡,变化的只是"发给虚拟机的
        // 位置更新频率"。
        const bool shouldSend =
            !m_positionThrottle.isValid() || m_positionThrottle.elapsed() >= kPositionThrottleMs;
        // 诊断日志:只在按键处于按下状态(拖拽过程中)才打——平时悬停
        // 移动这里调用频率很高,全打的话没法看。目的是拿到一次完整拖拽
        // (press → 一串 move → release)的连续记录,跟前面 press/release
        // 的日志拼起来看,确认加了节流之后这一串消息在"发出去"这个环节
        // 里的实际频率——之前那版日志里几百条 move 全部不间断地打出来,
        // 现在应该能看到明显被摁下来的间隔。
        if (currentButtonMask() != 0 && shouldSend) {
            // 补上 frameSize/widgetSize——这是排查"坐标换算本身是否正确"
            // 最直接的证据:widgetToVmCoords() 用的缩放比例就是这两个尺寸
            // 的比值。如果 frameSize 跟虚拟机里"显示设置"看到的实际分辨率
            // 对不上(比如分辨率跟随一直没真正生效,视频这边还停在旧尺寸;
            // 或者反过来视频这边已经变了但发送坐标算出来的 vmPos 没有跟着
            // 变化的比例走),这里就能直接看出来,不用再靠猜。
            qDebug() << "[spiceview] mouseMove(dragging, sent) localPos=" << event->pos()
                     << "vmPos=" << vmPos << "frameSize=" << m_frame.size()
                     << "widgetSize=" << size() << "mask=0x" << Qt::hex << currentButtonMask()
                     << Qt::dec;
        }
        if (shouldSend) {
            m_client->sendMousePosition(vmPos.x(), vmPos.y(), m_frame.width(), m_frame.height(),
                                         currentButtonMask());
            m_positionThrottle.restart();
        }
    }
    QWidget::mouseMoveEvent(event);
}

void SpiceView::enterEvent(QEvent *event)
{
    m_mouseInside = true;
    if (m_cursorVisible) {
        update();
    }
    QWidget::enterEvent(event);
}

void SpiceView::leaveEvent(QEvent *event)
{
    m_mouseInside = false;
    update(); // 离开 widget 范围之后不应该继续显示我们叠加的这份指针
    QWidget::leaveEvent(event);
}

void SpiceView::setCursorShape(const QImage &image, int hotspotX, int hotspotY)
{
    m_cursorImage = image;
    m_cursorHotspot = QPoint(hotspotX, hotspotY);
    m_cursorVisible = true;
    // 相对模式下不看 m_mouseInside——那个标记是绝对模式下物理鼠标进出
    // widget 范围时维护的,相对模式下鼠标一直被这个 widget 抓住,新形状
    // 一到就应该立刻重绘,不依赖那个标记的状态。
    if (m_mouseInside || m_relativeMode) {
        update();
    }
}

void SpiceView::setCursorPosition(int vmX, int vmY)
{
    const QPoint oldVmPos = m_relativeCursorVmPos;
    m_relativeCursorVmPos = QPoint(vmX, vmY);
    if (!m_relativeMode) {
        return;
    }
    // 相对模式下服务端推送指针位置的频率基本跟本地鼠标移动同频(常常是
    // 每秒上百次),如果像之前那样每次都调用不带参数的 update()(等价于
    // 让整个 widget 失效),会导致 paintEvent() 里
    // painter.drawImage(rect(), m_frame) 那一行以远超视频本身帧率
    // (30fps)的频率重绘整帧画面——在没有 GPU 合成、走软件渲染路径的
    // 环境下,这本身就是肉眼可见的"闪烁",而且是一个跟上面 mouseMoveEvent()
    // 那次回声判断逻辑完全独立的成因,之前那一版修复完全没有碰到这一层,
    // 用户反馈的"提示信息一直在闪烁"很可能主要就是这里导致的。
    //
    // 这里改成只让 Qt 重绘"指针可能出现的区域"——旧位置∪新位置各自按指针
    // 图案实际尺寸和热点偏移算出的矩形——而不是整个 widget。
    // paintEvent() 内部的绘制调用不需要跟着改:Qt 的绘制引擎本来就会把
    // 这次 update() 请求之外的区域直接跳过(用已有的后备缓冲内容拼接),
    // 只有请求的脏矩形范围会真正执行像素级别的绘制,重绘成本随之大幅下降。
    if (m_cursorVisible && !m_cursorImage.isNull()) {
        const QRect oldRect(vmToWidgetCoords(oldVmPos) - m_cursorHotspot, m_cursorImage.size());
        const QRect newRect(vmToWidgetCoords(m_relativeCursorVmPos) - m_cursorHotspot,
                             m_cursorImage.size());
        update(oldRect.united(newRect));
    } else {
        update();
    }
}

void SpiceView::setRelativeMouseMode(bool relative)
{
    // 诊断日志:上一版就打在这里("是不是要提前 return"判断之前),结果
    // 已经证实了——用户只点了一次工具栏按钮、期间完全没动鼠标,这个方法
    // 却在几秒内被连续调用了 500 多次,relative 参数严格 true/false 交替,
    // 直到用户按 Ctrl+Alt 那一下才停。这个 PoC 里能触发
    // SpiceClient::requestMouseMode() 的只有工具栏按钮和 Ctrl+Alt 两处,
    // 都只在真实用户操作时各调一次,所以这不是本地代码的问题:是虚拟机/
    // 服务端那一侧的 mouse-mode 状态自己在没有新请求的情况下反复横跳,
    // 大概率是虚拟机里还有类似 usb-tablet 这样会自动重新申明"支持绝对
    // 定位"的设备,在服务端跟我们请求的相对模式打架。
    //
    // 客户端这层没法阻止服务端来回翻,但可以避免每一次翻转都原样跟着
    // 完整走一遍 grabMouse()/releaseMouse()/warp/badge——那正是抖动和
    // 闪烁的直接来源,而且高频的抓取/释放还会挤占事件循环,导致 Ctrl+Alt
    // 这类按键迟迟排不上处理。这里把"收到通知"和"真正执行切换动作"拆开:
    // 收到通知只记下最新目标值(m_pendingRelativeMode),真正执行切换动作
    // 交给 applyRelativeMouseMode(),由 m_modeDebounceTimer 限速调用,见
    // 该定时器在构造函数里的注释。
    static quint64 s_callSeq = 0;
    qDebug() << "[spiceview][relmode] setRelativeMouseMode() call#" << ++s_callSeq
             << "relative=" << relative << "current m_relativeMode=" << m_relativeMode;

    m_pendingRelativeMode = relative;
    if (m_modeDebounceTimer->isActive()) {
        // 冷却窗口内——已经有一次切换动作刚执行过,这次先只更新目标值,
        // 等冷却结束由定时器的 timeout 处理里统一决定要不要应用。
        return;
    }
    if (m_relativeMode == relative) {
        return;
    }
    applyRelativeMouseMode(relative);
    m_modeDebounceTimer->start(kModeDebounceMs);
}

void SpiceView::applyRelativeMouseMode(bool relative)
{
    m_relativeMode = relative;
    if (m_relativeMode) {
        // 用户反馈过"切进相对模式之后,鼠标捕获似乎会造成一次点击 down,
        // 移动就变成拖动"——不管这个虚假的按下状态具体是从哪一层冒出来的
        // (进入相对模式前残留的绝对模式按键状态、还是这次抓取切换本身在
        // 某些窗口系统下的副作用,单靠这个 PoC 目前掌握的信息还没法百分百
        // 确证根因),在建立这段"整段相对模式会话"级别的抓取之前,先无条件
        // 兜底清一次:如果这时候 m_buttonMask 还记着任何按键是按下状态,
        // 强制补发对应的 release 并释放掉可能还占着的绝对模式抓取
        // (forceReleaseHeldButtons() 本来就是为这种"疑似状态没同步"场景
        // 写的,见它自己的实现注释)。这样不管虚假按下状态从哪来,进入相对
        // 模式这一刻发给虚拟机的按键状态必定是干净的 0,不会带着任何残留
        // 状态导致之后的移动被虚拟机当成拖动处理。
        forceReleaseHeldButtons();

        // 独立于 mousePressEvent/mouseReleaseEvent 那套按键期间的临时抓取
        // (m_mouseGrabbed)——这是"整段相对模式会话"级别的持续抓取,不因为
        // 某次按键松开就跟着释放。两者共用同一个 Qt::grabMouse()/
        // releaseMouse(),下面 mousePressEvent/mouseReleaseEvent 已经改成
        // m_relativeMode 为 true 时不再自己管抓取,避免互相打架、提前把
        // 这里设的抓取释放掉。
        grabMouse();
        // 实测复现过的问题:进入相对模式是靠点工具栏上的按钮触发的,
        // 键盘焦点在那次点击之后停在按钮/工具栏上,不在这个 widget 上——
        // grabMouse() 只抓指针,不抢键盘焦点,结果 Ctrl+Alt 退出手势的
        // 按键事件根本没送到这里的 keyPressEvent,表现成"怎么按都退不出
        // 相对模式"。这里显式抢一次焦点,保证退出手势一定能被这个 widget
        // 收到。
        setFocus(Qt::OtherFocusReason);
        // 从窗口中心开始,给后续任意方向的移动留出空间;真正的指针叠加
        // 位置交给虚拟机侧通过 cursorPositionChanged 推送过来的坐标决定
        // (见 setCursorPosition()),这里挪动的只是本地物理指针,纯粹是为了
        // 有地方"跑"，不代表虚拟机侧指针的真实位置。
        const QPoint center = rect().center();
        QCursor::setPos(mapToGlobal(center));
        m_localMousePos = center;
        // mouseMoveEvent() 里相对模式的 dx/dy 是"这次坐标 - 上一次坐标"
        // (m_relativeLastPos),这里就是那个"上一次坐标"的起点——跟上面
        // warp 的目标点保持一致,不然进入相对模式后收到的第一个 move 事件
        // 会凭空算出一截不存在的位移。
        m_relativeLastPos = center;
    } else {
        releaseMouse();
    }
    update();
}

void SpiceView::setCursorHidden()
{
    m_cursorVisible = false;
    update();
}

void SpiceView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    // 窗口(这个 widget)大小变了,通知虚拟机把桌面分辨率跟着调整——对应
    // virt-viewer 里"跟随窗口自动调整虚拟机分辨率"的行为。
    // SpiceClient::updateDisplayResolution() 内部走的是 spice-client-glib
    // 自带的 1 秒防抖,这里不用自己再包一层节流,拖拽调整窗口大小的过程
    // 中不会真的每个像素变化都发一次协议消息。
    //
    // 用这个 widget 自己的像素尺寸,而不是顶层窗口的尺寸——顶层窗口还包含
    // 标题栏/状态栏这些"画面之外"的部分,虚拟机分辨率应该跟着实际显示
    // 画面的这块区域走,不是跟着整个窗口(包括那些边框)走。
    //
    // 请求的宽高在这里就先各自往下取偶——host_recorder 那边的 H264 编码器
    // (libx264,4:2:0 色度采样)本来就要求宽高是偶数,内部会做同样的取偶。
    // 之前发生过“虚拟机分辨率真的被设成了奇数尺寸(比如 1101),
    // host_recorder 那边取偶后的编码器尺寸(1100)跟它自己重新抓到的原始
    // 奇数尺寸永远对不上,导致断线重连死循环”的问题——host_recorder 那边
    // 已经修了比较逻辑本身,但从源头上就不请求奇数分辨率,能避免这类奇偶
    // 不一致的情况从一开始就发生,双保险。
    if (m_client) {
        m_client->updateDisplayResolution(width() & ~1, height() & ~1);
    }
}

static bool qtButtonToSpice(Qt::MouseButton qtButton, int *spiceButton, int *maskBit)
{
    switch (qtButton) {
    case Qt::LeftButton:
        *spiceButton = SPICE_MOUSE_BUTTON_LEFT;
        *maskBit = SPICE_MOUSE_BUTTON_MASK_LEFT;
        return true;
    case Qt::MiddleButton:
        *spiceButton = SPICE_MOUSE_BUTTON_MIDDLE;
        *maskBit = SPICE_MOUSE_BUTTON_MASK_MIDDLE;
        return true;
    case Qt::RightButton:
        *spiceButton = SPICE_MOUSE_BUTTON_RIGHT;
        *maskBit = SPICE_MOUSE_BUTTON_MASK_RIGHT;
        return true;
    default:
        return false;
    }
}

void SpiceView::mousePressEvent(QMouseEvent *event)
{
    setFocus(Qt::MouseFocusReason);

    int spiceButton = 0;
    int maskBit = 0;
    if (qtButtonToSpice(event->button(), &spiceButton, &maskBit)) {
        const bool wasIdle = (m_buttonMask == 0);
        m_buttonMask |= maskBit;
        // 显式抓取:见 spiceview.h 里 m_mouseGrabbed 的注释——只在"之前没有
        // 任何按键按下"到"现在有按键按下"这个瞬间抓取一次,后续嵌套按下
        // 别的按键不重复抓取(grabMouse() 本身也不是可重入计数的,重复调用
        // 没有意义)。
        if (wasIdle && !m_mouseGrabbed && !m_relativeMode) {
            // 相对模式下已经有 setRelativeMouseMode() 建立的、跨整个会话的
            // 持续抓取了,这里不重复抓——如果这里也 grabMouse()/走
            // m_mouseGrabbed=true,松开按键时下面 mouseReleaseEvent 会把
            // 相对模式那份抓取也一起误释放掉。
            grabMouse();
            m_mouseGrabbed = true;
        }
        // 见 spiceview.h 里 m_grabWatchdog 的注释——每次真正按下(不管是
        // 不是新抓取,嵌套按下第二个键也一样)都重新拨一次看门狗。
        m_grabWatchdog->start(kGrabWatchdogMs);
        // 诊断日志:排查"虚拟机里鼠标松开状态没同步"这个问题时,如果这个
        // bug 还会复现,用户抓到的日志里 press/release 是否严格配对(同一个
        // button press 之后一定跟着一次同 button 的 release,mask 变化
        // 也应该完全对称)是判断"是不是 Qt 事件真的没送到"的关键证据——
        // 不要在这轮修复"看起来解决了"之后就把这两行日志删掉。上一轮拿到
        // 的真实日志已经证明这里的 press/release 是严格配对的(mask 0x1
        // 到 0x0 一次不落),排除了"Qt 事件被吞"这个假设,所以问题出在这个
        // 方法往下游发的协议消息本身,而不是这里有没有调用到——加上
        // inputsChannel 是否就绪、发给虚拟机的坐标,这两项之前没有可见的
        // 数据,便于继续排查。
        // press 本身不发位置(见下面注释),但这里顺便算一次 vmPos 只是为了
        // 打日志用,跟 mouseMove 那边的 frameSize/widgetSize 对照——方便
        // 确认按下瞬间的坐标换算基准跟拖拽过程中是不是一致的。
        qDebug() << "[spiceview] mousePress button=" << event->button() << "localPos="
                 << event->pos() << "vmPos=" << widgetToVmCoords(event->pos())
                 << "frameSize=" << m_frame.size() << "widgetSize=" << size() << "mask=0x"
                 << Qt::hex << m_buttonMask << Qt::dec
                 << "inputsReady=" << (m_client && m_client->isInputsChannelReady());
        if (m_client) {
            // 注意:这里不再像上一轮那样在按键事件之前额外补发一次
            // sendMousePosition()——那是我在排查这轮问题时加的,参考
            // spice-gtk 自己的 src/spice-widget.c 发现它的 button-press
            // 处理函数(button_event())只调用
            // spice_inputs_channel_button_press(),完全不带位置,位置只从
            // motion-notify(对应这里的 mouseMoveEvent)单独发送。按下前
            // 额外插入一条"位置+新 mask"的消息,是这一版跟参考实现之间一个
            // 不必要的协议行为差异,不确定是不是它导致了虚拟机侧状态没跟上
            // (比如被当成移动到新位置的同时已经按下,跟紧接着的 PRESS
            // 消息顺序上有重叠),这里改成跟参考实现完全一致的做法:按键
            // 事件只发按键,不夹带位置。
            m_client->sendMouseButtonPress(spiceButton, m_buttonMask);
        }
    }
    QWidget::mousePressEvent(event);
}

void SpiceView::mouseReleaseEvent(QMouseEvent *event)
{
    int spiceButton = 0;
    int maskBit = 0;
    if (qtButtonToSpice(event->button(), &spiceButton, &maskBit)) {
        m_buttonMask &= ~maskBit;
        qDebug() << "[spiceview] mouseRelease button=" << event->button()
                 << "mask=0x" << Qt::hex << m_buttonMask << Qt::dec
                 << "inputsReady=" << (m_client && m_client->isInputsChannelReady());
        if (m_client) {
            m_client->sendMouseButtonRelease(spiceButton, m_buttonMask);
        }
        // 最后一个按键也松开了,对应释放上面 mousePressEvent 里做的显式抓取
        // ——不能反过来放在判断 maskBit 之前,要确保是"清掉这一位之后确实
        // 变成 0"才释放,嵌套多键按下/松开的顺序才不会提前释放掉抓取。
        if (m_buttonMask == 0 && m_mouseGrabbed && !m_relativeMode) {
            releaseMouse();
            m_mouseGrabbed = false;
            m_grabWatchdog->stop();
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void SpiceView::wheelEvent(QWheelEvent *event)
{
    // 之前这个方法完全没有实现,QWidget 默认的 wheelEvent 什么都不做——
    // 这就是"鼠标滚轮好像不好使"的根因,不是转发出了问题,是压根没转发。
    //
    // SPICE 协议没有专门的"滚轮"消息,参照 spice-gtk 0.42 的参考实现
    // (src/spice-widget.c 的 scroll_event())确认:滚轮被建模成两个虚拟
    // 按键——SPICE_MOUSE_BUTTON_UP(向上滚一格)/SPICE_MOUSE_BUTTON_DOWN
    // (向下滚一格),每一格都是"按下立刻松开"(参考实现里的
    // press_and_release(),等价于我们这里连续调用一次
    // sendMouseButtonPress + sendMouseButtonRelease),不是持续按住;
    // button_state 参数传的是当前已经按下的鼠标按键掩码(不含滚轮本身),
    // 跟这里的 currentButtonMask() 对应。
    //
    // Qt 的 QWheelEvent::angleDelta() 单位是 1/8 度,一格实体滚轮通常是
    // 120(15 度)。参考实现在处理触控板等设备的 smooth scroll
    // (GDK_SCROLL_SMOOTH)时,是把每次事件的 delta 累加起来,攒够一整格
    // 才真正发一次 press_and_release,这里照抄同一种做法——不能每次
    // wheelEvent 都直接各自独立取整,那样大量小于一格的滚动量会直接被
    // 舍弃成 0,表现为"滚轮几乎没反应"(尤其是触控板双指滚动这种小步幅、
    // 高频率的场景)。
    if (!m_client) {
        QWidget::wheelEvent(event);
        return;
    }

    m_wheelAccumY += event->angleDelta().y();
    const int buttonState = currentButtonMask();
    while (std::abs(m_wheelAccumY) >= kWheelStep) {
        if (m_wheelAccumY > 0) {
            m_client->sendMouseButtonPress(SPICE_MOUSE_BUTTON_UP, buttonState);
            m_client->sendMouseButtonRelease(SPICE_MOUSE_BUTTON_UP, buttonState);
            m_wheelAccumY -= kWheelStep;
        } else {
            m_client->sendMouseButtonPress(SPICE_MOUSE_BUTTON_DOWN, buttonState);
            m_client->sendMouseButtonRelease(SPICE_MOUSE_BUTTON_DOWN, buttonState);
            m_wheelAccumY += kWheelStep;
        }
    }
    event->accept();
}

void SpiceView::forceReleaseHeldButtons()
{
    // 兜底路径,不是这次问题已确认的根因修复——正常情况下不应该走到这里:
    // 只要每次 mousePressEvent 都有对应的 mouseReleaseEvent 送达,
    // m_buttonMask 应该始终能正确清零。会调用这个方法,是因为怀疑窗口在
    // 拖动/缩放操作期间(之前用 startSystemMove/Resize 时)、或者窗口失去
    // 激活焦点时,操作系统/窗口管理器把本该送到这个 widget 的
    // mouseReleaseEvent"吞掉"了,导致 m_buttonMask 里错误地一直记着某个
    // 按键"按下"的状态,而虚拟机那边(收到过 press、没收到过对应 release)
    // 也就一直认为这个键是按住的。
    //
    // 这里做的事情很直接:把 m_buttonMask 里当前记着"按下"的每一位,都
    // 补发一次对应的 sendMouseButtonRelease,然后把本地状态清零——跟真正
    // 的 mouseReleaseEvent 路径发的是同一个协议调用,只是补发的时机和
    // 触发源不一样(由 MainWindow 在窗口失去激活状态时主动调用,而不是
    // 由真实的鼠标事件触发)。
    if (m_buttonMask == 0) {
        return;
    }

    qWarning() << "[spiceview] 检测到窗口失焦时仍有按键处于按下状态(mask=0x"
               << Qt::hex << m_buttonMask << "),强制补发 release 修正";

    struct ButtonInfo
    {
        int spiceButton;
        int maskBit;
    };
    static const ButtonInfo kButtons[] = {
        {SPICE_MOUSE_BUTTON_LEFT, SPICE_MOUSE_BUTTON_MASK_LEFT},
        {SPICE_MOUSE_BUTTON_MIDDLE, SPICE_MOUSE_BUTTON_MASK_MIDDLE},
        {SPICE_MOUSE_BUTTON_RIGHT, SPICE_MOUSE_BUTTON_MASK_RIGHT},
    };

    for (const auto &b : kButtons) {
        if (m_buttonMask & b.maskBit) {
            m_buttonMask &= ~b.maskBit;
            if (m_client) {
                m_client->sendMouseButtonRelease(b.spiceButton, m_buttonMask);
            }
        }
    }
    m_buttonMask = 0;
    // 同上,兜底路径也要对称地释放掉显式抓取,不然窗口失焦这一次事件处理
    // 完之后,widget 会一直占着系统级别的鼠标抓取不放,后续任何窗口都收不到
    // 鼠标事件了(这比"按键状态没同步"严重得多,必须严格对称)。
    if (m_mouseGrabbed) {
        releaseMouse();
        m_mouseGrabbed = false;
    }
    // 不管这次是被看门狗自己的超时回调调用(定时器本来就是单次触发,已经
    // 自然停了),还是被 MainWindow 在窗口失焦时主动调用(这种情况下定时器
    // 可能还在倒数,必须显式停掉,不然稍后它自己醒过来发现按键早就清空了,
    // 空转一次没有意义)。
    m_grabWatchdog->stop();
}

// ---------------------------------------------------------------------
// 键盘扫描码转换
// ---------------------------------------------------------------------
// Qt 在 Linux/X11(xcb 平台插件)下,QKeyEvent::nativeScanCode() 返回的是
// X11/XKB keycode。X11 keycode 相对 Linux evdev keycode 有一个固定的 +8
// 偏移(这是 X11 的历史包袱,前 8 个 keycode 保留)。
//
// 巧合(其实是历史必然)的是:Linux evdev 的基础键盘区(1~88,对应
// Esc、数字行、QWERTY 主字母区、小键盘、F1~F12 等)跟 PC/AT Set-1(XT)
// 扫描码在数值上是完全一致的——SPICE inputs channel 的
// spice_inputs_channel_key_press() 要的正好就是 Set-1 扫描码。
// 所以对这部分按键,直接 `nativeScanCode() - 8` 就是可以发给 SPICE 的
// 扫描码,不需要一张查表。
//
// 方向键/Insert/Delete/Home/End/PageUp/PageDown/小键盘 Enter/右 Ctrl/右
// Alt——这些在 AT Set-1 里是"0xE0 前缀 + 单字节"的扩展扫描码。
// spice_inputs_channel_key_press() 的编码规则在 mainwindow.cpp 的
// handleKeyCombo() 那次已经确认过、不是猜的:"去掉 0xE0 前缀、剩下那个
// 字节跟 0x100 做或运算"(kDelete = 0x53 | 0x100 那几个常量),这里复用
// 同一条规则,不是重新臆测。
//
// 缺的是另一半:这些键的 X11 keycode 是多少、对应的 Set-1 扩展字节是
// 多少。base 区那个"X11 keycode - 8 直接就是 Set-1 字节"的巧合,只在
// evdev keycode 1~88(Esc~F12 那一段)成立,过了这个范围 evdev 的编号
// 跟 Set-1 扩展字节完全对不上(比如方向键 Up 的 evdev keycode 是
// 103,Set-1 扩展字节却是 0x48),没有公式可以直接套,只能查表。下面
// 这张表里的 evdev keycode(= X11 keycode - 8)是 Linux 内核
// include/uapi/linux/input-event-codes.h 里 15 年没变过的稳定 ABI
// (KEY_UP=103、KEY_LEFT=105 等),Set-1 扩展字节是标准 PC/AT XT 扫描码
// 表(几十年没变过的行业标准,不是哪个驱动私有的东西),两边都是可以
// 查文档核实的公开事实,不是猜的;唯一没法在这个沙箱环境里实机验证的
// 是"这台机器的 X11/XKB 是不是真的用标准 evdev keycode 映射"——
// 现代 Linux 发行版(xf86-input-evdev/libinput)这一层几乎不会有例外,
// 但严谨起见还是建议你实机连上之后拿方向键/Delete/Home/End 这几个键
// 测一下,不对的话把这张表里对应的 evdev keycode 改掉即可,不用改
// 别的逻辑。
//
// 没覆盖、这一版故意留白的:PrintScreen/Pause(Set-1 里是不规则的多字节
// 序列,不是简单的"0xE0+单字节",复杂度不值当先做)、各类多媒体键(音量/
// 播放暂停等,没有统一标准,不同键盘差异较大,云电脑场景用得也少)。
namespace {
constexpr quint32 kBaseScancodeMax = 0x58; // F12

// key: evdev keycode(= X11 keycode - 8);value: AT Set-1 扩展扫描码
// (已经跟 0x100 或运算过,可以直接传给 SpiceClient::sendKeyPress/
// sendKeyRelease)。
quint32 extendedScancodeForEvdevKeycode(quint32 evdevKeycode)
{
    switch (evdevKeycode) {
    case 103: return 0x48 | 0x100; // KEY_UP
    case 108: return 0x50 | 0x100; // KEY_DOWN
    case 105: return 0x4B | 0x100; // KEY_LEFT
    case 106: return 0x4D | 0x100; // KEY_RIGHT
    case 102: return 0x47 | 0x100; // KEY_HOME
    case 107: return 0x4F | 0x100; // KEY_END
    case 104: return 0x49 | 0x100; // KEY_PAGEUP
    case 109: return 0x51 | 0x100; // KEY_PAGEDOWN
    case 110: return 0x52 | 0x100; // KEY_INSERT
    case 111: return 0x53 | 0x100; // KEY_DELETE
    case 96:  return 0x1C | 0x100; // KEY_KPENTER(小键盘 Enter)
    case 98:  return 0x35 | 0x100; // KEY_KPSLASH(小键盘 /,实机验证过
                                    // x11Keycode=106、qtKey=47,evdev
                                    // keycode 106-8=98,跟 KEY_KPSLASH 对得
                                    // 上;基础字节 0x35 跟主键盘区的 "/" 是
                                    // 同一个,靠扩展前缀区分,不是写错)
    case 97:  return 0x1D | 0x100; // KEY_RIGHTCTRL(跟左 Ctrl 同一个基础
                                    // 字节 0x1D,靠扩展前缀区分左右,不是
                                    // 写错)
    case 100: return 0x38 | 0x100; // KEY_RIGHTALT(同理,跟左 Alt 共用
                                    // 基础字节 0x38)
    case 125: return 0x5B | 0x100; // KEY_LEFTMETA(跟 handleKeyCombo() 里
                                    // kLWin 用的是同一个值,这里补上直接
                                    // 按键场景)
    case 126: return 0x5C | 0x100; // KEY_RIGHTMETA
    case 139: return 0x5D | 0x100; // KEY_COMPOSE(菜单键)
    default:  return 0;
    }
}
} // namespace

void SpiceView::keyPressEvent(QKeyEvent *event)
{
    // 诊断日志:只在相对模式下打,平时正常使用不受影响——用户反馈"必须
    // 非常快速反复按 Ctrl+Alt 才能退出",怀疑不是这里判断逻辑本身有问题
    // (逻辑能生效,只是没能"及时"生效),而是被同一时间段内爆发的鼠标移动
    // 事件挤占了事件循环处理这个按键事件的时机——这里打出每一次按键事件到达
    // 时 modifiers() 的实际值,配合上面 mouseMoveEvent 里的 move# 序号一起看,
    // 能确认按键事件是不是真的被大量鼠标事件"卡住"、迟迟没被处理到。
    if (m_relativeMode) {
        qDebug() << "[spiceview][relmode] keyPress key=" << event->key()
                 << "modifiers=" << event->modifiers() << "isAutoRepeat=" << event->isAutoRepeat();
    }
    if (m_relativeMode && (event->modifiers() & Qt::ControlModifier) &&
        (event->modifiers() & Qt::AltModifier)) {
        // 相对模式的退出手势——只在相对模式下才拦这个组合,绝对模式下
        // Ctrl+Alt+其它键该怎么转发给虚拟机(比如某些编辑器/IDE 的快捷键)
        // 完全不受影响。这里直接消费掉、不转发给虚拟机:退出手势本身不是
        // 用户想让虚拟机看到的按键。真正切回绝对模式要等
        // SpiceClient::mouseModeChanged 信号确认之后由 setRelativeMouseMode()
        // 触发,这里只负责发请求。
        //
        // 这两个键当中先按下的那一个(比如先按 Ctrl)在只有它自己按下时
        // 并不满足这个条件,已经被当成普通按键转发给虚拟机了——这里不会
        // 补发它的 release,但用户物理松开时对应的 keyReleaseEvent 会照常
        // 转发一次 release,虚拟机侧不会卡在"一直按着"的状态,不需要额外
        // 处理。
        if (m_client) {
            m_client->requestMouseMode(false);
        }
        return;
    }

    if (event->isAutoRepeat()) {
        // 简化处理:这一版 PoC 不转发按键自动重复,只发首次按下/松开。
        return;
    }

    const quint32 x11Keycode = event->nativeScanCode();
    const quint32 xtScancode = x11Keycode - 8;

    if (xtScancode >= 1 && xtScancode <= kBaseScancodeMax) {
        if (m_client) {
            m_client->sendKeyPress(xtScancode);
        }
    } else {
        const quint32 extended = extendedScancodeForEvdevKeycode(xtScancode);
        if (extended != 0) {
            if (m_client) {
                m_client->sendKeyPress(extended);
            }
        } else {
            qWarning() << "[spiceview] 未收录的扩展扫描码,忽略: x11Keycode=" << x11Keycode
                       << "qtKey=" << event->key();
        }
    }
    // 不调用 QWidget::keyPressEvent,避免这个按键被本地当成 Tab/快捷键处理掉。
}

void SpiceView::keyReleaseEvent(QKeyEvent *event)
{
    if (event->isAutoRepeat()) {
        return;
    }

    const quint32 x11Keycode = event->nativeScanCode();
    const quint32 xtScancode = x11Keycode - 8;

    if (xtScancode >= 1 && xtScancode <= kBaseScancodeMax) {
        if (m_client) {
            m_client->sendKeyRelease(xtScancode);
        }
    } else {
        const quint32 extended = extendedScancodeForEvdevKeycode(xtScancode);
        if (extended != 0 && m_client) {
            m_client->sendKeyRelease(extended);
        }
        // 跟 keyPressEvent 不一样,这里没收录的扩展键松开事件不打警告——
        // 按下的时候已经警告过一次了,松开再警告一次纯属重复噪音。
    }
}
