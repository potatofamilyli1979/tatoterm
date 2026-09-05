// 顺序很关键:必须先包含 glib/gio/spice-client 这些 C 头文件,再包含会
// 拉入 <QObject> 的 spiceclient.h。原因:Qt 默认会把 `signals`/`slots`/
// `emit` 定义成宏(signals -> public 等),而 glib 的 gio/gdbusintrospection.h
// 里刚好有个结构体字段就叫 `signals`(GDBusSignalInfo **signals;)。如果
// Qt 的宏先生效,这个字段名会被展开成 `public:`,直接编译报语法错误。
// 反过来,先让这些 glib 头文件在 Qt 宏出现之前完成解析,就不会有这个问题
// (glib 有 include guard,之后不会被重新展开)。
#include <spice-client.h>
#include <spice/enums.h>
#include <spice/vd_agent.h>

#include "spiceclient.h"

#include <QClipboard>
#include <QDebug>
#include <QGuiApplication>
#include <QHash>
#include <QMimeData>
#include <QPointer>
#include <QTimer>

// ---------------------------------------------------------------------
// Impl:所有 GObject/SpiceSession 相关的状态和回调都关在这里,spiceclient.h
// 完全看不到这些类型。
// ---------------------------------------------------------------------
struct SpiceClient::Impl
{
    SpiceClient *self = nullptr;

    SpiceSession *session = nullptr;
    SpiceMainChannel *mainChannel = nullptr;
    SpiceInputsChannel *inputsChannel = nullptr;
    // webdav 通道对象本身——跟 inputsChannel 一样,这是个"跟着 session 走"
    // 的普通引用(channel 由 session 拥有),不需要我们 ref/unref。
    SpiceWebdavChannel *webdavChannel = nullptr;
    // 是否已经对 webdavChannel 调用过 spice_channel_connect()——只需要调
    // 一次,重复调没有意义(而且没必要每次 setSharedDirectory() 都重新
    // 触发一次 channel 握手)。webdav 通道跟 inputs/cursor 不一样的地方在
    // 于:通道对象出现的时机(服务端决定)和"用户想不想共享目录"这件事
    // (本地决定)互相独立、谁先谁后不确定,所以要专门用这个标记记录"已经
    // 连过了没",而不能像 inputs 那样在 onChannelNew() 里直接无条件连。
    bool webdavConnectIssued = false;
    // 本地是否已经配置了共享目录——onChannelNew() 里第一次见到 webdav
    // 通道时,靠这个标记判断"要不要现在就连";setSharedDirectory() 里
    // 后来才配置的话,靠这个标记加上已经拿到手的 webdavChannel 指针判断
    // "该补一次连接了"。
    bool wantWebdavChannel = false;

    // 见 onChannelNew() 里 webdav 分支的注释——两个触发路径(通道出现 /
    // 用户配置了共享目录)谁先谁后不确定,统一走这个函数判断"两个条件是不
    // 是都满足了,该连了"。
    void tryConnectWebdavChannel()
    {
        if (wantWebdavChannel && webdavChannel != nullptr && !webdavConnectIssued) {
            qDebug() << "[spiceclient] webdav 通道满足连接条件,发起连接";
            spice_channel_connect(SPICE_CHANNEL(webdavChannel));
            webdavConnectIssued = true;
        }
    }

    // ---- 剪贴板共享状态 ----
    //
    // 防回环用的标记:guest 剪贴板抓取(main-clipboard-selection-grab)
    // 处理完之后,我们会把拿到的文本塞进本地 Qt 剪贴板
    // (QClipboard::setText())——这个操作本身会触发 Qt 的
    // QClipboard::dataChanged 信号,如果不加区分,会被
    // handleLocalClipboardChanged() 当成"本地用户又复制了新内容",反过来
    // 再 spice_main_channel_clipboard_selection_grab() 一次通知虚拟机,
    // 形成一次没有意义的回声(虽然不是真正的死循环——虚拟机收到的还是它
    // 自己刚发过来的内容,数据不会越变越大,但徒增没用的协议往返)。这里
    // 用一个简单的布尔标记而不是更复杂的机制,是因为 GLib 主循环和 Qt
    // 事件循环这个 PoC 里本来就是同一个线程轮流 pump 的(见构造函数里
    // glibPumpTimer 的注释),不存在真正的多线程竞争,一个布尔位就够安全。
    bool applyingRemoteClipboard = false;

    static gboolean onClipboardSelectionGrab(SpiceMainChannel * /*main*/, guint selection,
                                              guint32 *types, guint ntypes, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD) {
            // 只做标准剪贴板(Ctrl+C/Ctrl+V 那个),X11 的 PRIMARY(鼠标选中
            // 即复制、中键粘贴)/SECONDARY 这个 PoC 不跟着转发。
            return FALSE;
        }
        bool hasText = false;
        for (guint i = 0; i < ntypes; ++i) {
            if (types[i] == VD_AGENT_CLIPBOARD_UTF8_TEXT) {
                hasText = true;
                break;
            }
        }
        if (!hasText) {
            qDebug() << "[spiceclient] 虚拟机剪贴板抓取:没有文本类型,忽略(图片/文件剪贴板这个"
                        "PoC 还没做)";
            return FALSE;
        }
        // 不像 spice-gtk 那样把"拥有权"交给本地窗口系统、等真正粘贴的时候
        // 才按需去要数据(那是 GTK 剪贴板原生支持的懒加载机制)——Qt 的
        // QClipboard 没有对等的"按需回调"接口,只能立刻请求数据、立刻塞进
        // 本地剪贴板。代价是即使用户最后没有在本地粘贴,这次数据搬运也已经
        // 发生了,但普通文本剪贴板内容通常很小,这点开销可以接受。真正的
        // 数据在 onClipboardSelectionData() 里到达。
        qDebug() << "[spiceclient] 虚拟机剪贴板抓取,请求文本内容";
        spice_main_channel_clipboard_selection_request(impl->mainChannel,
                                                        VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD,
                                                        VD_AGENT_CLIPBOARD_UTF8_TEXT);
        return TRUE;
    }

    static void onClipboardSelectionData(SpiceMainChannel *main, guint selection, guint type,
                                          gpointer data, guint size, gpointer userData)
    {
        Q_UNUSED(main);
        auto *impl = static_cast<Impl *>(userData);
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD || type != VD_AGENT_CLIPBOARD_UTF8_TEXT) {
            return;
        }
        // 虚拟机传过来的文本是不是 CRLF 换行,取决于虚拟机那边的
        // spice-vdagent/Guest Tools 版本有没有声明 CRLF 能力——声明了的话
        // (典型的是 Windows 客户机)按 UTF-8 解出来的字符串里的 \r\n 换成
        // Linux/本地这边期望的 \n,不然粘贴到本地编辑器里会看到每行多出来
        // 一个 ^M 或者整段变成一行(取决于具体编辑器怎么处理 \r)。
        QString text = QString::fromUtf8(static_cast<const char *>(data), static_cast<int>(size));
        if (impl->mainChannel != nullptr &&
            spice_main_channel_agent_test_capability(impl->mainChannel, VD_AGENT_CAP_GUEST_LINEEND_CRLF)) {
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        }
        qDebug() << "[spiceclient] 收到虚拟机剪贴板文本," << text.size() << "个字符,写入本地剪贴板";
        impl->applyingRemoteClipboard = true;
        QGuiApplication::clipboard()->setText(text);
        impl->applyingRemoteClipboard = false;
    }

    static void onClipboardSelectionRelease(SpiceMainChannel * /*main*/, guint selection,
                                             gpointer userData)
    {
        Q_UNUSED(userData);
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD) {
            return;
        }
        // 虚拟机那边清空了剪贴板选中——这个 PoC 不需要特别处理什么(本地
        // 剪贴板内容继续保留,不用跟着清空,这跟大多数远程桌面客户端的
        // 直觉行为一致:虚拟机那边"没有可复制的内容了"不代表本地用户想
        // 丢掉刚才复制的东西)。这里留空只是为了让日志能看到这个事件发生
        // 过,方便排查"为什么虚拟机粘贴不出东西了"这类问题。
        qDebug() << "[spiceclient] 虚拟机剪贴板释放(没有可复制的内容了)";
    }

    static gboolean onClipboardSelectionRequest(SpiceMainChannel *main, guint selection, guint type,
                                                 gpointer userData)
    {
        Q_UNUSED(userData);
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD || type != VD_AGENT_CLIPBOARD_UTF8_TEXT) {
            // notify() 传空数据表示"要的这个类型我们给不了",不能什么都不
            // 回——spice-gtk 内部在等这个回应,不回的话虚拟机那边的粘贴请求
            // 会一直挂起到超时。
            spice_main_channel_clipboard_selection_notify(main, selection, type, nullptr, 0);
            return FALSE;
        }

        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        if (mime == nullptr || !mime->hasText()) {
            spice_main_channel_clipboard_selection_notify(main, selection, type, nullptr, 0);
            return FALSE;
        }

        QString text = mime->text();
        // 反方向的换行转换:本地(Linux)剪贴板里的文本内部统一是 \n,发给
        // 声明了 CRLF 能力的虚拟机(典型是 Windows)之前转成 \r\n,不然
        // Windows 记事本这类对 \r\n 有要求的老程序会把整段粘贴内容显示成
        // 一行。
        if (spice_main_channel_agent_test_capability(main, VD_AGENT_CAP_GUEST_LINEEND_CRLF)) {
            text.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
        }
        const QByteArray utf8 = text.toUtf8();
        qDebug() << "[spiceclient] 虚拟机请求本地剪贴板文本,发送" << utf8.size() << "字节";
        spice_main_channel_clipboard_selection_notify(
            main, selection, type, reinterpret_cast<const guchar *>(utf8.constData()),
            static_cast<size_t>(utf8.size()));
        return TRUE;
    }

    // spice_usb_device_manager_get() 文档明确写的是"weak reference"——跟
    // session 是 1:1 关系,内部挂在 session 自己的 priv 上,session 销毁时
    // 会跟着一起销毁,我们这边不能也不应该对它调用 g_object_unref()。
    SpiceUsbDeviceManager *usbManager = nullptr;
    // 我们自己对外暴露的 handle(quintptr)-> SpiceUsbDevice* 缓存,每次
    // SpiceClient::listUsbDevices() 调用时整体重建一次。这里的 SpiceUsbDevice*
    // 是我们自己 g_boxed_copy() 出来的独立引用,不依赖 manager 内部
    // get_devices() 临时数组的生命周期,disconnectFromHost()/析构时要记得
    // 用 g_boxed_free() 全部释放掉,不然会泄漏。
    QHash<quintptr, SpiceUsbDevice *> usbDeviceCache;

    QTimer *glibPumpTimer = nullptr;

    // ---- GObject 回调(必须是普通 C 函数指针,不能是成员函数/lambda-with-capture) ----

    // "agent-connected" 是 SpiceMainChannel 的 GObject 属性,不是普通信号,
    // 要用 GObject 通用的 "notify::<属性名>" 机制订阅它的变化——回调签名是
    // GObject 规定好的 (GObject*, GParamSpec*, gpointer),跟其他自定义信号
    // 的回调签名不一样,不能偷懒复用别的回调。
    //
    // 只在属性变成 TRUE 的那一刻才发 agentConnected() 信号:变回 FALSE
    // (比如虚拟机那边 agent 挂了/重启)目前没有对应的 UI 反应需要做,发了
    // 也没人处理,没必要为了"完整性"平白多发信号。
    static void onAgentConnectedNotify(GObject *object, GParamSpec *pspec, gpointer userData)
    {
        Q_UNUSED(pspec);
        auto *impl = static_cast<Impl *>(userData);
        gboolean agentConnectedNow = FALSE;
        g_object_get(object, "agent-connected", &agentConnectedNow, NULL);
        if (!agentConnectedNow) {
            return;
        }
        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(pub, [pub]() { emit pub->agentConnected(); }, Qt::QueuedConnection);
    }

    // "mouse-mode" 也是 GObject 属性(int,SPICE_MOUSE_MODE_SERVER/CLIENT
    // 这两个取值之一),不是信号,同样走 "notify::<属性名>" 这套机制订阅。
    static void onMouseModeNotify(GObject *object, GParamSpec *pspec, gpointer userData)
    {
        Q_UNUSED(pspec);
        auto *impl = static_cast<Impl *>(userData);
        gint mode = SPICE_MOUSE_MODE_CLIENT;
        g_object_get(object, "mouse-mode", &mode, NULL);
        const bool relative = (mode == SPICE_MOUSE_MODE_SERVER);
        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(
            pub, [pub, relative]() { emit pub->mouseModeChanged(relative); }, Qt::QueuedConnection);
    }

    static void onChannelNew(SpiceSession *session, SpiceChannel *channel, gpointer userData)
    {
        Q_UNUSED(session);
        auto *impl = static_cast<Impl *>(userData);
        int type = -1;
        int id = -1;
        g_object_get(channel, "channel-type", &type, "channel-id", &id, NULL);

        qDebug() << "[spice] channel-new type=" << spice_channel_type_to_string(type) << "id=" << id;

        g_signal_connect(channel, "channel-event", G_CALLBACK(Impl::onChannelEvent), impl);

        if (SPICE_IS_MAIN_CHANNEL(channel)) {
            impl->mainChannel = SPICE_MAIN_CHANNEL(channel);
            // main channel 由 spice_session_connect() 自己连,不用管。
            //
            // 这一行是这轮排查"缩放后虚拟机分辨率不跟着变"才找到的真正
            // 缺失项——查了 spice-gtk 0.42 源码(src/channel-main.c)才发现,
            // spice_main_channel_update_display() 设置的 SpiceDisplayConfig
            // 里 display_state 字段其实是原样保留上一次的值,不会主动置成
            // DISPLAY_ENABLED;而 spice_main_channel_send_monitor_config()
            // 组装真正发给虚拟机的 VDAgentMonitorsConfig 消息时,只会把
            // display_state == DISPLAY_ENABLED 的 display 塞进去,状态不是
            // ENABLED 的会被跳过。display_state 只有一个地方会被设成
            // ENABLED:spice_main_channel_update_display_enabled()——而这
            // 个函数我们之前完全没调用过。也就是说之前
            // updateDisplayResolution()/flushDisplayResolution() 看起来
            // 都"成功"了(agentConnected=true,sent=true),但组装出来的
            // MonitorsConfig 消息里其实根本没包含 display 0 这个显示器,
            // 虚拟机收到的是一条"没有任何显示器"的空配置,自然什么都不会
            // 变。spice-gtk 自己的 SpiceDisplay 控件是在显示区域"就绪"的时候
            // 调一次这个函数启用 display 0(见 spice-widget.c 里
            // update_ready() 那段),这里补上等价的调用——只需要调一次,
            // update=FALSE 是因为这时候还没有真实的分辨率数值,不需要立刻
            // 触发一次发送,后面第一次 updateDisplayResolution() 调用时
            // display_state 已经是 ENABLED,自然就会被正确包含进去。
            spice_main_channel_update_display_enabled(impl->mainChannel, 0, TRUE, FALSE);

            // 剪贴板共享的四个信号都挂在 main channel 上——main channel 是
            // spice_session_connect() 自己连的(不需要我们调
            // spice_channel_connect()),这几个信号从这一刻起就能收到虚拟机
            // 那边的剪贴板事件了。
            g_signal_connect(channel, "main-clipboard-selection-grab",
                             G_CALLBACK(Impl::onClipboardSelectionGrab), impl);
            g_signal_connect(channel, "main-clipboard-selection",
                             G_CALLBACK(Impl::onClipboardSelectionData), impl);
            g_signal_connect(channel, "main-clipboard-selection-release",
                             G_CALLBACK(Impl::onClipboardSelectionRelease), impl);
            g_signal_connect(channel, "main-clipboard-selection-request",
                             G_CALLBACK(Impl::onClipboardSelectionRequest), impl);

            // 分辨率同步补发——见 spiceclient.h 里 agentConnected() 信号
            // 的注释:第一次 updateDisplayResolution() 往往在 agent 握手
            // 完成之前就发出去了,会被 spice-gtk 内部静默丢弃。这里订阅
            // agent-connected 属性变化,agent 真正就绪的时候通知上层
            // (main.cpp)用当前窗口尺寸补发一次。
            g_signal_connect(channel, "notify::agent-connected",
                             G_CALLBACK(Impl::onAgentConnectedNotify), impl);

            // 绝对/相对鼠标模式——见 spiceclient.h 里 mouseModeChanged()
            // 信号的注释。这里只是订阅通知,主动请求切换走
            // requestMouseMode()(用户点工具栏按钮时才调),这里不主动请求
            // 任何模式,服务端汇报的初始值是什么就是什么(正常情况下新
            // 会话默认就是 SPICE_MOUSE_MODE_CLIENT,不需要我们再显式请求
            // 一次)。
            g_signal_connect(channel, "notify::mouse-mode", G_CALLBACK(Impl::onMouseModeNotify),
                             impl);
        } else if (SPICE_IS_INPUTS_CHANNEL(channel)) {
            impl->inputsChannel = SPICE_INPUTS_CHANNEL(channel);
            // 关键的一行:去读了 spice-gtk 0.42 的源码(src/spice-widget.c 的
            // channel_new() 处理函数)才确认——display/cursor/inputs/smartcard
            // 这几个 channel 并不是 SpiceSession 自动连的,而是靠 GTK 的
            // SpiceDisplay 控件在自己的 channel-new 回调里手动调用
            // spice_channel_connect() 连起来的(usbredir 是
            // usb-device-manager.c 自动连,playback/record 是 spice-audio.c
            // 自动连,所以之前那几个能连上,inputs 连不上)。我们这个 PoC 没有
            // SpiceDisplay,所以必须自己在这里补上这一步,inputs channel
            // 才会真正开始握手。
            spice_channel_connect(channel);
        } else if (SPICE_IS_CURSOR_CHANNEL(channel)) {
            // 连这个通道主要是为了拿"当前应该显示哪个指针图案"(形状+
            // 热点)——client/绝对鼠标模式下 cursor-move 不会触发,位置由
            // SpiceView 自己的本地鼠标坐标决定,见 cursorShapeChanged 信号
            // 的注释。但切到 server/相对模式之后 cursor-move 就会触发了
            // (见 cursorPositionChanged 信号的注释),这里无条件订阅——
            // 多余的信号连接不会有副作用,只是在还没切到相对模式时这个
            // 回调根本不会被调用。
            g_signal_connect(channel, "cursor-set", G_CALLBACK(Impl::onCursorSet), impl);
            g_signal_connect(channel, "cursor-hide", G_CALLBACK(Impl::onCursorHide), impl);
            g_signal_connect(channel, "cursor-reset", G_CALLBACK(Impl::onCursorReset), impl);
            g_signal_connect(channel, "cursor-move", G_CALLBACK(Impl::onCursorMove), impl);
            spice_channel_connect(channel);
        } else if (SPICE_IS_WEBDAV_CHANNEL(channel)) {
            // 本地目录映射用的通道——同样不是 SpiceSession 自动连的(翻过
            // spice-gtk 0.42 全部源码确认过,见 spiceclient.h 里
            // setSharedDirectory() 的详细注释),但跟 inputs/cursor 不一样
            // 的地方是:这里不能无条件 spice_channel_connect()——只有真正
            // 配置了共享目录才应该连,不然会把一个空目录/默认目录暴露给
            // 虚拟机(SpiceSession "shared-dir" 属性是有默认值的,默认是
            // 当前用户的"公共"目录)。具体判断逻辑统一放在
            // tryConnectWebdavChannel() 里,这里只负责记下通道对象、然后
            // 问一次"现在能连了吗"。
            impl->webdavChannel = SPICE_WEBDAV_CHANNEL(channel);
            impl->tryConnectWebdavChannel();
        }
        // display 这一版 PoC 依然故意不连:画面走独立的视频端口 H264 管线,
        // 不需要 SPICE 自己的 display channel。
    }

    static void onCursorSet(SpiceChannel * /*channel*/, gint width, gint height, gint hotX,
                             gint hotY, gpointer rgba, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);
        if (rgba == nullptr || width <= 0 || height <= 0) {
            // 默认光标(没有自定义形状)——当成"隐藏我们自己画的这一份",
            // 让系统/窗口自己的箭头光标露出来就行。
            SpiceClient *pub = impl->self;
            QMetaObject::invokeMethod(pub, [pub]() { emit pub->cursorHidden(); },
                                       Qt::QueuedConnection);
            return;
        }
        // rgba 指向的内存只在这次信号调用期间有效(spice-gtk 内部下一次
        // 更新就可能释放/复用),必须在这里立刻深拷贝一份出来,不能只存指针。
        // QImage 的 RGBA8888 格式跟 spice-client-glib 给的字节序(R,G,B,A、
        // 直通 alpha)刚好一致,tightly-packed(没有行 padding),可以直接
        // 按 width*4 的 stride 构造。
        QImage image(static_cast<const uchar *>(rgba), width, height, width * 4,
                     QImage::Format_RGBA8888);
        image = image.copy(); // 强制深拷贝,脱离原始指针的生命周期

        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(
            pub, [pub, image, hotX, hotY]() { emit pub->cursorShapeChanged(image, hotX, hotY); },
            Qt::QueuedConnection);
    }

    static void onCursorHide(SpiceChannel * /*channel*/, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);
        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(pub, [pub]() { emit pub->cursorHidden(); },
                                   Qt::QueuedConnection);
    }

    static void onCursorReset(SpiceChannel * /*channel*/, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);
        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(pub, [pub]() { emit pub->cursorHidden(); },
                                   Qt::QueuedConnection);
    }

    // 只在 server/相对鼠标模式下会触发——见 spiceclient.h 里
    // cursorPositionChanged 信号的注释。x/y 是虚拟机画面像素坐标。
    static void onCursorMove(SpiceChannel * /*channel*/, gint x, gint y, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);
        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(
            pub, [pub, x, y]() { emit pub->cursorPositionChanged(x, y); }, Qt::QueuedConnection);
    }

    static void onChannelDestroy(SpiceSession *session, SpiceChannel *channel, gpointer userData)
    {
        Q_UNUSED(session);
        auto *impl = static_cast<Impl *>(userData);
        if (SPICE_IS_MAIN_CHANNEL(channel) && impl->mainChannel == SPICE_MAIN_CHANNEL(channel)) {
            impl->mainChannel = nullptr;
        }
        if (SPICE_IS_INPUTS_CHANNEL(channel) && impl->inputsChannel == SPICE_INPUTS_CHANNEL(channel)) {
            impl->inputsChannel = nullptr;
            QMetaObject::invokeMethod(impl->self, [impl]() { emit impl->self->inputsChannelReady(false); },
                                       Qt::QueuedConnection);
        }
        if (SPICE_IS_WEBDAV_CHANNEL(channel) && impl->webdavChannel == SPICE_WEBDAV_CHANNEL(channel)) {
            impl->webdavChannel = nullptr;
            // 通道没了,已经发过的 connect 请求自然也失效了——如果这个
            // channel 对象后面又被重新创建(比如服务端断线重连),
            // tryConnectWebdavChannel() 需要能重新连一次,所以这个标记也
            // 要一起清掉,不能只清指针。
            impl->webdavConnectIssued = false;
            QMetaObject::invokeMethod(impl->self, [impl]() { emit impl->self->webdavChannelReady(false); },
                                       Qt::QueuedConnection);
        }
    }

    // ---- USB 重定向相关回调 ----
    //
    // device-added/device-removed/device-error 这三个是 SpiceUsbDeviceManager
    // 自己的信号,只要 usbManager(进而 session)还活着就可能触发,而
    // usbManager/session 的销毁完全由我们自己(disconnectFromHost())驱动,
    // 所以这几个回调触发的时候 impl 一定还有效,可以放心直接用 impl->self,
    // 不需要像下面两个异步完成回调那样额外做生命周期保护。
    static void onUsbDeviceAdded(SpiceUsbDeviceManager *manager, SpiceUsbDevice *device,
                                  gpointer userData)
    {
        Q_UNUSED(manager);
        Q_UNUSED(device);
        auto *impl = static_cast<Impl *>(userData);
        queueUsbListChanged(impl->self);
    }

    static void onUsbDeviceRemoved(SpiceUsbDeviceManager *manager, SpiceUsbDevice *device,
                                    gpointer userData)
    {
        Q_UNUSED(manager);
        Q_UNUSED(device);
        auto *impl = static_cast<Impl *>(userData);
        queueUsbListChanged(impl->self);
    }

    static void onUsbDeviceError(SpiceUsbDeviceManager *manager, SpiceUsbDevice *device,
                                  GError *error, gpointer userData)
    {
        Q_UNUSED(manager);
        auto *impl = static_cast<Impl *>(userData);
        gchar *descC = spice_usb_device_get_description(device, nullptr);
        const QString description = QString::fromUtf8(descC ? descC : "USB 设备");
        const QString message = QString::fromUtf8(error != nullptr ? error->message : "未知错误");
        g_free(descC);

        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(
            pub, [pub, description, message]() { emit pub->usbDeviceError(description, message); },
            Qt::QueuedConnection);
        queueUsbListChanged(pub);
    }

    static void queueUsbListChanged(SpiceClient *pub)
    {
        QMetaObject::invokeMethod(pub, [pub]() { emit pub->usbDeviceListChanged(); },
                                   Qt::QueuedConnection);
    }

    // connect_device_async()/disconnect_device_async() 这两个异步操作是靠
    // GTask 排到 GLib 默认主循环上完成的,完成时机不受我们控制——如果用户
    // 点了"连接"之后马上就断开了这个 SpiceClient(甚至整个窗口都关掉了),
    // 这个 Impl 早就被析构掉了,但排队的 GTask 回调仍然会在将来某次
    // pumpGlibMainLoop() 里被触发(哪怕触发的是另一个 SpiceClient 实例的
    // 定时器——g_main_context_default() 是进程级全局的,不是每个
    // SpiceClient 各自独立一份)。所以这里绝不能直接存一个裸的 Impl*/
    // SpiceClient* 到回调里,得用 QPointer<SpiceClient>,回调触发时如果
    // SpiceClient 已经被销毁,QPointer 会自动变成 nullptr,直接跳过,不会
    // 访问已经释放的内存。这跟前面三个 device-added/removed/error 信号
    // 回调的情况不一样:那几个只会在 session/usbManager 还活着(也就是
    // Impl 还活着)的时候触发。
    struct UsbAsyncCtx {
        QPointer<SpiceClient> client;
        QString description;
    };

    static void onUsbConnectFinished(GObject *source, GAsyncResult *res, gpointer userData)
    {
        auto *ctx = static_cast<UsbAsyncCtx *>(userData);
        GError *error = nullptr;
        spice_usb_device_manager_connect_device_finish(SPICE_USB_DEVICE_MANAGER(source), res, &error);
        if (ctx->client) {
            SpiceClient *pub = ctx->client.data();
            if (error != nullptr) {
                const QString description = ctx->description;
                const QString message = QString::fromUtf8(error->message);
                QMetaObject::invokeMethod(
                    pub, [pub, description, message]() { emit pub->usbDeviceError(description, message); },
                    Qt::QueuedConnection);
            }
            queueUsbListChanged(pub);
        }
        if (error != nullptr) {
            g_error_free(error);
        }
        delete ctx;
    }

    static void onUsbDisconnectFinished(GObject *source, GAsyncResult *res, gpointer userData)
    {
        auto *ctx = static_cast<UsbAsyncCtx *>(userData);
        GError *error = nullptr;
        spice_usb_device_manager_disconnect_device_finish(SPICE_USB_DEVICE_MANAGER(source), res, &error);
        if (ctx->client) {
            SpiceClient *pub = ctx->client.data();
            if (error != nullptr) {
                const QString description = ctx->description;
                const QString message = QString::fromUtf8(error->message);
                QMetaObject::invokeMethod(
                    pub, [pub, description, message]() { emit pub->usbDeviceError(description, message); },
                    Qt::QueuedConnection);
            }
            queueUsbListChanged(pub);
        }
        if (error != nullptr) {
            g_error_free(error);
        }
        delete ctx;
    }

    static void onChannelEvent(SpiceChannel *channel, SpiceChannelEvent event, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);

        int type = -1;
        g_object_get(channel, "channel-type", &type, NULL);
        const QString channelType = QString::fromUtf8(spice_channel_type_to_string(type));

        QString eventName;
        switch (event) {
        case SPICE_CHANNEL_OPENED: eventName = QStringLiteral("OPENED"); break;
        case SPICE_CHANNEL_SWITCHING: eventName = QStringLiteral("SWITCHING"); break;
        case SPICE_CHANNEL_CLOSED: eventName = QStringLiteral("CLOSED"); break;
        case SPICE_CHANNEL_ERROR_CONNECT: eventName = QStringLiteral("ERROR_CONNECT"); break;
        case SPICE_CHANNEL_ERROR_TLS: eventName = QStringLiteral("ERROR_TLS"); break;
        case SPICE_CHANNEL_ERROR_LINK: eventName = QStringLiteral("ERROR_LINK"); break;
        case SPICE_CHANNEL_ERROR_AUTH: eventName = QStringLiteral("ERROR_AUTH"); break;
        case SPICE_CHANNEL_ERROR_IO: eventName = QStringLiteral("ERROR_IO"); break;
        default: eventName = QStringLiteral("NONE"); break;
        }

        QString errMsg;
        if (event >= SPICE_CHANNEL_ERROR_CONNECT) {
            const GError *err = spice_channel_get_error(channel);
            if (err) {
                errMsg = QString::fromUtf8(err->message);
            }
        }

        SpiceClient *pub = impl->self;
        QMetaObject::invokeMethod(
            pub,
            [pub, channelType, eventName, errMsg, type, event]() {
                emit pub->channelEvent(channelType, eventName);
                if (event == SPICE_CHANNEL_OPENED && type == SPICE_CHANNEL_MAIN) {
                    emit pub->connected();
                }
                if (event == SPICE_CHANNEL_OPENED && type == SPICE_CHANNEL_INPUTS) {
                    emit pub->inputsChannelReady(true);
                }
                if (event == SPICE_CHANNEL_OPENED && type == SPICE_CHANNEL_WEBDAV) {
                    emit pub->webdavChannelReady(true);
                }
                if (event >= SPICE_CHANNEL_ERROR_CONNECT) {
                    emit pub->errorOccurred(
                        QStringLiteral("%1 channel error: %2 (%3)").arg(channelType, eventName, errMsg));
                }
                if (event == SPICE_CHANNEL_CLOSED && type == SPICE_CHANNEL_MAIN) {
                    emit pub->disconnected();
                }
            },
            Qt::QueuedConnection);
    }
};

SpiceClient::SpiceClient(QObject *parent)
    : QObject(parent), d(std::make_unique<Impl>())
{
    d->self = this;

    // GLib 主循环桥接:最简单粗暴的做法——定时 pump 一下 GLib 的默认 main
    // context。g_main_context_iteration(ctx, FALSE) 在没有待处理事件时几乎
    // 是零开销的一次 poll,所以间隔给到 8ms(~120Hz)对 CPU 占用影响很小,
    // 换来的是键鼠转发的低延迟。更"正确"的做法是把 GMainContext 的 fd 通过
    // QSocketNotifier 接进 Qt 的事件循环(g_main_context_query +
    // g_main_context_check),避免轮询——这个 PoC 先不做,留作后续优化项。
    d->glibPumpTimer = new QTimer(this);
    connect(d->glibPumpTimer, &QTimer::timeout, this, &SpiceClient::pumpGlibMainLoop);
    d->glibPumpTimer->start(8);

    // 剪贴板共享:监听 Qt 全局剪贴板——注意这是进程级单例,构造函数里连
    // 一次就够,不需要每次 connectToHost() 都重新连一遍(那样会导致同一个
    // 信号被连接多次,touch 一次本地剪贴板会触发好几次
    // handleLocalClipboardChanged())。main channel 还没建立的时候
    // (d->mainChannel == nullptr)handleLocalClipboardChanged() 内部会自己
    // 判断、直接跳过,不会有空指针问题。
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
            &SpiceClient::handleLocalClipboardChanged);
}

SpiceClient::~SpiceClient()
{
    disconnectFromHost();
}

void SpiceClient::pumpGlibMainLoop()
{
    GMainContext *ctx = g_main_context_default();
    while (g_main_context_pending(ctx)) {
        g_main_context_iteration(ctx, FALSE);
    }
}

void SpiceClient::handleLocalClipboardChanged()
{
    if (d->applyingRemoteClipboard) {
        // 这次变化是我们自己刚才把虚拟机剪贴板内容写进本地剪贴板引起的,
        // 不是本地用户新复制的东西——不要回声通知虚拟机,详见
        // Impl::applyingRemoteClipboard 的注释。
        return;
    }
    if (!d->mainChannel) {
        // 还没连上(或者 main channel 还没建立),没有地方可以通知,静默
        // 跳过——等 main channel 建立之后,如果用户还没换过剪贴板内容,
        // 虚拟机那边照样可以在需要的时候通过
        // main-clipboard-selection-request 主动来问我们要(见
        // Impl::onClipboardSelectionRequest()),不依赖这里补发一次抓取。
        return;
    }

    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (mime == nullptr || !mime->hasText()) {
        // 本地剪贴板变成了不是文本的东西(图片、文件列表,或者被清空)——
        // 这个 PoC 没有能力转发这些,主动 release 掉,让虚拟机知道"现在
        // 问我们也要不到东西了",而不是让它以为我们还占着剪贴板、去问了
        // 却得到一个空回应。
        qDebug() << "[spiceclient] 本地剪贴板变化,但不是文本内容,释放剪贴板抓取";
        spice_main_channel_clipboard_selection_release(d->mainChannel,
                                                        VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD);
        return;
    }

    qDebug() << "[spiceclient] 本地剪贴板出现新文本,通知虚拟机";
    guint32 types[] = {VD_AGENT_CLIPBOARD_UTF8_TEXT};
    spice_main_channel_clipboard_selection_grab(d->mainChannel, VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD,
                                                types, 1);
}

void SpiceClient::connectToHost(const ConnectParams &params)
{
    if (d->session) {
        disconnectFromHost();
    }

    d->session = spice_session_new();

    g_object_set(d->session,
                 "host", params.host.toUtf8().constData(),
                 NULL);

    if (params.port != 0) {
        const QByteArray portStr = QByteArray::number(params.port);
        g_object_set(d->session, "port", portStr.constData(), NULL);
    }
    if (params.tlsPort != 0) {
        const QByteArray tlsPortStr = QByteArray::number(params.tlsPort);
        g_object_set(d->session, "tls-port", tlsPortStr.constData(), NULL);
    }
    if (!params.password.isEmpty()) {
        g_object_set(d->session, "password", params.password.toUtf8().constData(), NULL);
    }
    if (!params.caFile.isEmpty()) {
        g_object_set(d->session, "ca-file", params.caFile.toUtf8().constData(), NULL);
    }

    g_signal_connect(d->session, "channel-new", G_CALLBACK(Impl::onChannelNew), d.get());
    g_signal_connect(d->session, "channel-destroy", G_CALLBACK(Impl::onChannelDestroy), d.get());

    // USB 重定向:spice_usb_device_manager_get() 第一次调用时会给这个
    // session 创建(并挂靠)一个 SpiceUsbDeviceManager,不需要等 session
    // 真正连上——manager 自己监听 session 的 "channel-new" 信号,usbredir
    // 通道握手成功之后会自动接管,不需要我们在 onChannelNew() 里插手。
    // 失败(err 非空)理论上不应该发生,因为链接期已经确认这份
    // spice-client-glib 是带 usbredir 支持编的,这里只是留一道防线。
    GError *usbErr = nullptr;
    d->usbManager = spice_usb_device_manager_get(d->session, &usbErr);
    if (d->usbManager == nullptr) {
        qDebug() << "[spiceclient] USB 重定向不可用:"
                  << (usbErr != nullptr ? usbErr->message : "未知原因");
    } else {
        g_signal_connect(d->usbManager, "device-added", G_CALLBACK(Impl::onUsbDeviceAdded), d.get());
        g_signal_connect(d->usbManager, "device-removed", G_CALLBACK(Impl::onUsbDeviceRemoved),
                          d.get());
        g_signal_connect(d->usbManager, "device-error", G_CALLBACK(Impl::onUsbDeviceError), d.get());
    }
    if (usbErr != nullptr) {
        g_error_free(usbErr);
    }

    // 本地目录映射:必须在 spice_session_connect() 之前设置好(会话属性
    // 设置的时机跟 host/port/password 是同一批,越早越保险——虽然
    // spice-session.c 里这两个属性是运行期也能改的,但没理由不在最一开始
    // 就把这次连接想要的状态设对)。
    //
    // 空字符串表示这次连接不共享任何目录——这里显式设一次空字符串,不依赖
    // g_param_spec_string 自带的默认值(默认是当前用户的"公共"目录),避免
    // "没配置目录映射"却意外共享了一个目录出去。webdav 通道要不要连,靠
    // tryConnectWebdavChannel() 里的 wantWebdavChannel 判断,不是靠这里的
    // 属性值本身。
    d->wantWebdavChannel = !params.sharedDirectory.isEmpty();
    g_object_set(d->session, "shared-dir",
                 params.sharedDirectory.isEmpty() ? "" : params.sharedDirectory.toUtf8().constData(),
                 NULL);
    g_object_set(d->session, "share-dir-ro", params.sharedDirectoryReadOnly ? TRUE : FALSE, NULL);
    // webdav 通道对象这时候大概率还没出现(要等服务端真正协商完才会触发
    // channel-new)——这里先问一次纯粹是为了防御性覆盖"极少数情况下通道
    // 已经先于这次调用存在"的可能(比如 disconnectFromHost() 之后很快又
    // connectToHost() 复用同一个 SpiceClient,理论上不应该发生,但加这一
    // 行不会有副作用,tryConnectWebdavChannel() 内部自己会判断条件是否
    // 满足)。
    d->tryConnectWebdavChannel();

    if (!spice_session_connect(d->session)) {
        emit errorOccurred(QStringLiteral("spice_session_connect() 直接返回失败(参数不对或会话已在连接中)"));
    }
}

void SpiceClient::disconnectFromHost()
{
    if (!d->session) {
        return;
    }

    // usbManager 是 session 的弱引用(见 Impl::usbManager 的注释),这里只
    // 是把我们自己持有的指针清空,不能对它调用 g_object_unref()——它会随
    // 下面 g_object_unref(d->session) 一起被清理。但我们自己缓存的那些
    // g_boxed_copy() 出来的 SpiceUsbDevice* 引用是我们独立持有的一份,
    // 必须在这里主动 g_boxed_free(),不然会泄漏。
    for (SpiceUsbDevice *dev : d->usbDeviceCache) {
        g_boxed_free(SPICE_TYPE_USB_DEVICE, dev);
    }
    d->usbDeviceCache.clear();
    d->usbManager = nullptr;

    spice_session_disconnect(d->session);
    g_object_unref(d->session);
    d->session = nullptr;
    d->mainChannel = nullptr;
    d->inputsChannel = nullptr;
    d->webdavChannel = nullptr;
    d->webdavConnectIssued = false;
    d->wantWebdavChannel = false;
}

bool SpiceClient::isInputsChannelReady() const
{
    return d->inputsChannel != nullptr;
}

void SpiceClient::sendKeyPress(quint32 xtScancode)
{
    if (!d->inputsChannel) {
        return;
    }
    spice_inputs_channel_key_press(d->inputsChannel, xtScancode);
}

void SpiceClient::sendKeyRelease(quint32 xtScancode)
{
    if (!d->inputsChannel) {
        return;
    }
    spice_inputs_channel_key_release(d->inputsChannel, xtScancode);
}

void SpiceClient::sendKeySequence(const QVector<quint32> &scancodes)
{
    if (!d->inputsChannel || scancodes.isEmpty()) {
        return;
    }
    for (int i = 0; i < scancodes.size(); ++i) {
        spice_inputs_channel_key_press(d->inputsChannel, scancodes[i]);
    }
    for (int i = scancodes.size() - 1; i >= 0; --i) {
        spice_inputs_channel_key_release(d->inputsChannel, scancodes[i]);
    }
}

bool SpiceClient::isAgentConnected() const
{
    if (!d->mainChannel) {
        return false;
    }
    gboolean connected = FALSE;
    g_object_get(d->mainChannel, "agent-connected", &connected, NULL);
    return connected;
}

void SpiceClient::setSharedDirectory(const QString &localPath, bool readOnly)
{
    if (!d->session) {
        qDebug() << "[spiceclient] setSharedDirectory: 还没有活着的 session,这次调用被忽略——目前"
                    "这个 PoC 里配置共享目录的入口是连接前的 ConnectParams.sharedDirectory,"
                    "这个方法主要是给\"连接过程中改变/开启共享\"这个场景用的";
        return;
    }
    // "shared-dir"/"share-dir-ro" 都是 G_PARAM_READWRITE(不是
    // CONSTRUCT_ONLY),spice-session.c 的 set_property 实现里改这两个值
    // 是真的会在运行期生效的(已经建好的 PhodavServer 会同步更新根目录/
    // 只读状态,见 spice_session_set_shared_dir() 源码),不需要重新连接
    // session。
    g_object_set(d->session, "shared-dir", localPath.isEmpty() ? "" : localPath.toUtf8().constData(),
                 NULL);
    g_object_set(d->session, "share-dir-ro", readOnly ? TRUE : FALSE, NULL);
    d->wantWebdavChannel = !localPath.isEmpty();

    // 实测反馈:改了共享目录之后,虚拟机那边(Windows 的 spice-webdavd /
    // Linux 客户机的 gvfs dav 后端)不会自己重新去读取根目录,得手动到
    // 虚拟机里重启一下 spice-webdavd 服务才能看到新内容——WebDAV 协议本身
    // 没有"服务端主动推送目录已变化"这种机制,大多数 WebDAV 客户端只在
    // "重新建立连接"这个时机才会重新 PROPFIND 根目录,单纯改我们这边
    // PhodavServer 的根路径不会触发对方重新枚举。这里主动把已经连上的
    // webdav 通道断开再重连一次(spice_channel_disconnect() 只是关掉底层
    // socket/重置连接状态,SpiceChannel 对象本身还在,可以直接再
    // spice_channel_connect() 一次,不需要等新的 channel-new),逼底层
    // virtio-serial 传输重新握手,尽量让虚拟机那边的 WebDAV 客户端也跟着
    // 重新连接、重新读一次最新目录——比每次都要求用户去虚拟机里手动重启
    // 服务体验好一些。reason 传 SPICE_CHANNEL_NONE 是不想触发一次多余的
    // channel-event 信号(那样会经过 onChannelEvent() 传到 UI 层,让人误以
    // 为发生了一次连接错误/中断,这里只是内部维护性质的重连,不该冒泡给
    // 用户看到)。但 guest 侧的 WebDAV 客户端具体会不会真的自动重连、要
    // 多久生效,取决于 spice-webdavd/gvfs 自己的重连策略,这边没法从客户端
    // 验证,需要接真实虚拟机确认这样做是不是真的免掉了手动重启这一步。
    if (d->webdavChannel != nullptr && d->webdavConnectIssued) {
        qDebug() << "[spiceclient] 共享目录内容变化,重连 webdav 通道,尝试让虚拟机侧免于手动重启服务";
        spice_channel_disconnect(SPICE_CHANNEL(d->webdavChannel), SPICE_CHANNEL_NONE);
        d->webdavConnectIssued = false;
    }
    d->tryConnectWebdavChannel();
}

void SpiceClient::clearSharedDirectory()
{
    setSharedDirectory(QString(), false);
}

QString SpiceClient::sharedDirectory() const
{
    if (!d->session) {
        return QString();
    }
    gchar *dir = nullptr;
    g_object_get(d->session, "shared-dir", &dir, NULL);
    const QString result = QString::fromUtf8(dir != nullptr ? dir : "");
    g_free(dir);
    return result;
}

bool SpiceClient::isSharedDirectoryReadOnly() const
{
    if (!d->session) {
        return true;
    }
    gboolean readOnly = TRUE;
    g_object_get(d->session, "share-dir-ro", &readOnly, NULL);
    return readOnly;
}

bool SpiceClient::isWebdavChannelReady() const
{
    return d->webdavChannel != nullptr;
}

void SpiceClient::updateDisplayResolution(int width, int height)
{
    if (!d->mainChannel || width <= 0 || height <= 0) {
        return;
    }
    // 诊断日志:分辨率没跟着变的时候,先看这一行里 agentConnected 是
    // true 还是 false——如果是 false,说明库内部 1 秒后真正要发送
    // MonitorsConfig 时会被直接挡在 agent_connected 检查那一步(见
    // isAgentConnected() 的注释),问题在虚拟机侧没装/没跑 agent,不用
    // 再往客户端这边找了。
    qDebug() << "[spiceclient] updateDisplayResolution" << width << "x" << height
             << "agentConnected=" << isAgentConnected();
    // display id 固定传 0(单显示器场景,跟 sendMousePosition 一致);
    // x/y 固定传 0(不支持多显示器摆放);update=TRUE 让库自己在 1 秒无
    // 后续变化之后再真正发送,拖拽调整窗口大小的过程中不会刷屏。
    spice_main_channel_update_display(d->mainChannel, 0, 0, 0, width, height, TRUE);
}

void SpiceClient::flushDisplayResolution()
{
    if (!d->mainChannel) {
        return;
    }
    const gboolean sent = spice_main_channel_send_monitor_config(d->mainChannel);
    qDebug() << "[spiceclient] flushDisplayResolution sent=" << static_cast<bool>(sent)
              << "agentConnected=" << isAgentConnected();
}

void SpiceClient::sendMousePosition(int x, int y, int width, int height, int buttonMask)
{
    Q_UNUSED(width);
    Q_UNUSED(height);
    if (!d->inputsChannel) {
        return;
    }
    // display id 固定传 0:这个 PoC 只考虑单显示器场景。
    spice_inputs_channel_position(d->inputsChannel, x, y, 0, buttonMask);
}

void SpiceClient::sendMouseButtonPress(int button, int buttonMask)
{
    if (!d->inputsChannel) {
        return;
    }
    spice_inputs_channel_button_press(d->inputsChannel, button, buttonMask);
}

void SpiceClient::sendMouseButtonRelease(int button, int buttonMask)
{
    if (!d->inputsChannel) {
        return;
    }
    spice_inputs_channel_button_release(d->inputsChannel, button, buttonMask);
}

void SpiceClient::sendMouseMotion(int dx, int dy, int buttonMask)
{
    if (!d->inputsChannel) {
        return;
    }
    // 不需要像 sendMousePosition() 那样自己在 SpiceView 那一层做节流——
    // 查过 spice-gtk 0.42 源码(src/channel-inputs.c 的
    // spice_inputs_channel_motion())确认,超过 ack 窗口时它是把 dx/dy
    // 累加到内部状态里等下次一起发,不是像 position() 那样直接丢弃,天然
    // 就不会丢失位移量,调用方不需要额外操心发送频率。
    spice_inputs_channel_motion(d->inputsChannel, dx, dy, buttonMask);
}

void SpiceClient::requestMouseMode(bool relative)
{
    if (!d->mainChannel) {
        return;
    }
    spice_main_channel_request_mouse_mode(d->mainChannel,
                                          relative ? SPICE_MOUSE_MODE_SERVER
                                                   : SPICE_MOUSE_MODE_CLIENT);
}

bool SpiceClient::isRelativeMouseMode() const
{
    if (!d->mainChannel) {
        return false;
    }
    gint mode = SPICE_MOUSE_MODE_CLIENT;
    g_object_get(d->mainChannel, "mouse-mode", &mode, NULL);
    return mode == SPICE_MOUSE_MODE_SERVER;
}

bool SpiceClient::isUsbRedirectionAvailable() const
{
    return d->usbManager != nullptr;
}

QVector<SpiceClient::UsbDeviceInfo> SpiceClient::listUsbDevices() const
{
    QVector<UsbDeviceInfo> result;
    if (!d->usbManager) {
        return result;
    }

    // 每次调用都整体重建一遍缓存——旧缓存里的引用先全部释放掉,不然设备
    // 拔出之后旧缓存会越攒越多、全是过期设备。UI 侧的用法约定是:每次要
    // 显示/刷新 USB 设备列表(包括收到 usbDeviceListChanged() 信号之后)都
    // 重新调一次这个方法拿新的 handle,不要长期持有旧的 handle。
    for (SpiceUsbDevice *dev : d->usbDeviceCache) {
        g_boxed_free(SPICE_TYPE_USB_DEVICE, dev);
    }
    d->usbDeviceCache.clear();

    GPtrArray *devices = spice_usb_device_manager_get_devices(d->usbManager);
    if (devices != nullptr) {
        for (guint i = 0; i < devices->len; ++i) {
            auto *dev = static_cast<SpiceUsbDevice *>(g_ptr_array_index(devices, i));
            // g_boxed_copy 拿自己独立的一份引用——这个临时数组下面马上就要
            // unref 掉了,缓存里存的必须是不依赖这个数组生命周期的副本。
            auto *ownedDev = static_cast<SpiceUsbDevice *>(g_boxed_copy(SPICE_TYPE_USB_DEVICE, dev));
            const quintptr handle = reinterpret_cast<quintptr>(ownedDev);
            d->usbDeviceCache.insert(handle, ownedDev);

            UsbDeviceInfo info;
            info.handle = handle;
            gchar *descC = spice_usb_device_get_description(dev, nullptr);
            info.description = QString::fromUtf8(descC != nullptr ? descC : "未知 USB 设备");
            g_free(descC);
            info.isConnected = spice_usb_device_manager_is_device_connected(d->usbManager, dev);
            GError *canRedirectErr = nullptr;
            info.canRedirect =
                spice_usb_device_manager_can_redirect_device(d->usbManager, dev, &canRedirectErr) == TRUE;
            if (canRedirectErr != nullptr) {
                g_error_free(canRedirectErr);
            }
            result.append(info);
        }
        g_ptr_array_unref(devices);
    }
    return result;
}

void SpiceClient::connectUsbDevice(quintptr handle)
{
    if (!d->usbManager) {
        return;
    }
    auto it = d->usbDeviceCache.constFind(handle);
    if (it == d->usbDeviceCache.constEnd()) {
        qDebug() << "[spiceclient] connectUsbDevice: handle 找不到对应设备,可能已经拔出或列表已经"
                    "刷新过——UI 需要重新调 listUsbDevices() 拿最新 handle";
        return;
    }
    SpiceUsbDevice *dev = it.value();

    GError *canRedirectErr = nullptr;
    if (!spice_usb_device_manager_can_redirect_device(d->usbManager, dev, &canRedirectErr)) {
        const QString message = QString::fromUtf8(
            canRedirectErr != nullptr ? canRedirectErr->message : "虚拟机侧没有空闲的 USB 重定向通道");
        if (canRedirectErr != nullptr) {
            g_error_free(canRedirectErr);
        }
        gchar *descC = spice_usb_device_get_description(dev, nullptr);
        const QString description = QString::fromUtf8(descC != nullptr ? descC : "USB 设备");
        g_free(descC);
        emit usbDeviceError(description, message);
        return;
    }

    gchar *descC = spice_usb_device_get_description(dev, nullptr);
    auto *ctx = new Impl::UsbAsyncCtx{QPointer<SpiceClient>(this),
                                       QString::fromUtf8(descC != nullptr ? descC : "USB 设备")};
    g_free(descC);
    // cancellable 传 nullptr:不需要主动取消这个异步操作——就算 SpiceClient
    // 在操作完成前就被析构了,完成回调里也是靠 ctx->client 这个 QPointer
    // 判断"目标还在不在",不依赖取消机制来保证安全,见 UsbAsyncCtx 的注释。
    spice_usb_device_manager_connect_device_async(d->usbManager, dev, nullptr,
                                                   Impl::onUsbConnectFinished, ctx);
}

void SpiceClient::disconnectUsbDevice(quintptr handle)
{
    if (!d->usbManager) {
        return;
    }
    auto it = d->usbDeviceCache.constFind(handle);
    if (it == d->usbDeviceCache.constEnd()) {
        qDebug() << "[spiceclient] disconnectUsbDevice: handle 找不到对应设备,可能已经拔出或列表"
                    "已经刷新过——UI 需要重新调 listUsbDevices() 拿最新 handle";
        return;
    }
    SpiceUsbDevice *dev = it.value();

    gchar *descC = spice_usb_device_get_description(dev, nullptr);
    auto *ctx = new Impl::UsbAsyncCtx{QPointer<SpiceClient>(this),
                                       QString::fromUtf8(descC != nullptr ? descC : "USB 设备")};
    g_free(descC);
    spice_usb_device_manager_disconnect_device_async(d->usbManager, dev, nullptr,
                                                      Impl::onUsbDisconnectFinished, ctx);
}
