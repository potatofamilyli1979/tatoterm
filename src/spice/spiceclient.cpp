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

#include "spice/spiceclient.h"

#include <QClipboard>
#include <QDebug>
#include <QGuiApplication>
#include <QHash>
#include <QMimeData>
#include <QPointer>
#include <QSettings>

#include "remotedisplay/clipboardpolicy.h"
#include <QTimer>

// ---------------------------------------------------------------------
// Impl:所有 GObject/SpiceSession 相关的状态和回调都关在这里,spiceclient.h
// 完全看不到这些类型。inputs/usbredir/webdav/clipboard 这几块从
// cmcc-spice-poc 原样迁移;display/cursor channel 是新增的。
// ---------------------------------------------------------------------
// ---------------------------------------------------------------------
// 代理（只支持 HTTP）
// ---------------------------------------------------------------------
//
// SPICE 这条走的是 **spice-gtk 自带的代理支持**（SpiceSession 的 "proxy" 属性，
// 一个 "[protocol://]host[:port]" 形式的字符串），不是我们 core/proxydialer 那
// 套自己拨 socket 的做法。理由是代价差很多：内置代理在传输层完成，TLS/证书
// 校验用的还是真实 host，每个通道的连接也都会自己走代理；自己拨就要替每个
// 通道维护 fd + 后台线程 + 生命周期，收益只是多支持一种代理协议。
//
// 两个实测出来的硬限制（Debian 13 / spice-client-glib 0.42）：
//   1. **只认 http**。设成 socks5:// 时库直接报
//      "Invalid uri scheme for proxy: socks5" 然后照旧直连。
//   2. userinfo 是**原样**塞进 `Proxy-Authorization: Basic` 的，不做百分号
//      解码：把密码里的 @ 写成 %40 发出去的凭据就是错的。所以只能拼原样的
//      `user:pass@`，密码里带 @ : / ? # 空格 这些会破坏 URI 结构的字符时
//      根本无法表达。
//
// 这两种情况都**明确报错，不静默直连**——用户设了代理就是要走代理，静默绕
// 过去比连不上更糟。文本用 QCoreApplication::translate() 而不是本地 helper，
// 因为这是自由函数（lupdate 只提取字面量，见 tools/i18n/README.md）。
namespace
{
// 返回空字符串 = 可以用；否则是给用户看的原因。
QString spiceProxyProblem(const ProxyConfig &proxy, const QString &password)
{
    if (proxy.type != ProxyType::Http) {
        return QCoreApplication::translate(
            "SpiceClient",
            "SPICE 只支持 HTTP 代理，不支持 SOCKS5。请把这条连接的代理改成 HTTP，或者改成不使用代理。");
    }
    // 这些字符会破坏 URI 结构（@ 分隔 userinfo/host，: 分隔用户和密码，
    // / ? # 是 URI 分隔符，空格要转义但我们发出去的凭据不会转义）。
    static const QString badChars = QStringLiteral("@:/?# ");
    for (QChar c : proxy.username + password) {
        if (badChars.contains(c)) {
            return QCoreApplication::translate(
                "SpiceClient",
                "SPICE 的 HTTP 代理不能使用带 @ : / ? # 或空格的代理用户名/密码。请改用不含这些字符的代理账号，或者不用代理。");
        }
    }
    return QString();
}

// 拼给 SpiceSession::proxy 的 URI。密码只在有用户名时才带上。
QString spiceProxyUri(const ProxyConfig &proxy, const QString &password)
{
    QString uri = QStringLiteral("http://");
    if (!proxy.username.isEmpty()) {
        uri += proxy.username;
        uri += QLatin1Char(':');
        uri += password;
        uri += QLatin1Char('@');
    }
    uri += proxy.host;
    uri += QLatin1Char(':');
    uri += QString::number(proxy.port);
    return uri;
}
} // namespace

struct SpiceClient::Impl
{
    SpiceClient *self = nullptr;

    SpiceSession *session = nullptr;
    SpiceMainChannel *mainChannel = nullptr;
    SpiceInputsChannel *inputsChannel = nullptr;
    SpiceDisplayChannel *displayChannel = nullptr;
    // display-invalidate/display-mark 只置一个"脏"标记，真正读取 primary
    // surface + 拷贝 + emit 信号统一放在 pumpGlibMainLoop() 里按 ~120Hz
    // 节拍做一次，不管这段时间内触发了多少次失效事件——避免画面变化频繁
    // 时无节制地整帧拷贝/emit。
    bool displayDirty = false;

    SpiceWebdavChannel *webdavChannel = nullptr;
    bool webdavConnectIssued = false;
    bool wantWebdavChannel = false;

    void tryConnectWebdavChannel()
    {
        if (wantWebdavChannel && webdavChannel != nullptr && !webdavConnectIssued) {
            qDebug() << "[spiceclient] webdav 通道满足连接条件,发起连接";
            spice_channel_connect(SPICE_CHANNEL(webdavChannel));
            webdavConnectIssued = true;
        }
    }

    // ---- 剪贴板共享状态 ----
    bool applyingRemoteClipboard = false;

    static gboolean onClipboardSelectionGrab(SpiceMainChannel * /*main*/, guint selection,
                                              guint32 *types, guint ntypes, gpointer userData)
    {
        // 远端 -> 本机方向。设计稿那个三态是能做出来的：agent 的 grab/request
        // 本来就是分方向的两组信号，"远端抓了剪贴板"(这里)和"远端来要我们的
        // 剪贴板"(onClipboardSelectionRequest)是两条独立的路。早先那句
        // "不是一个能简单拆成只发不收的 flag"是看错了。
        if (!clipboardpolicy::allowRemoteToLocal())
            return FALSE;
        auto *impl = static_cast<Impl *>(userData);
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD) {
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
            return FALSE;
        }
        spice_main_channel_clipboard_selection_request(impl->mainChannel,
                                                        VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD,
                                                        VD_AGENT_CLIPBOARD_UTF8_TEXT);
        return TRUE;
    }

    static void onClipboardSelectionData(SpiceMainChannel *main, guint selection, guint type,
                                          gpointer data, guint size, gpointer userData)
    {
        Q_UNUSED(main);
        // 同样是 远端 -> 本机：这是我们请求过来的数据，要写进本机剪贴板。
        if (!clipboardpolicy::allowRemoteToLocal())
            return;
        auto *impl = static_cast<Impl *>(userData);
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD || type != VD_AGENT_CLIPBOARD_UTF8_TEXT) {
            return;
        }
        QString text = QString::fromUtf8(static_cast<const char *>(data), static_cast<int>(size));
        if (impl->mainChannel != nullptr &&
            spice_main_channel_agent_test_capability(impl->mainChannel, VD_AGENT_CAP_GUEST_LINEEND_CRLF)) {
            text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        }
        impl->applyingRemoteClipboard = true;
        QGuiApplication::clipboard()->setText(text);
        impl->applyingRemoteClipboard = false;
    }

    static void onClipboardSelectionRelease(SpiceMainChannel * /*main*/, guint selection,
                                             gpointer userData)
    {
        Q_UNUSED(userData);
        Q_UNUSED(selection);
    }

    static gboolean onClipboardSelectionRequest(SpiceMainChannel *main, guint selection, guint type,
                                                 gpointer userData)
    {
        Q_UNUSED(userData);
        // 本机 -> 远端：远端来要我们本机剪贴板里的东西。
        if (!clipboardpolicy::allowLocalToRemote()) {
            spice_main_channel_clipboard_selection_notify(main, selection, type, nullptr, 0);
            return FALSE;
        }
        if (selection != VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD || type != VD_AGENT_CLIPBOARD_UTF8_TEXT) {
            spice_main_channel_clipboard_selection_notify(main, selection, type, nullptr, 0);
            return FALSE;
        }

        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        if (mime == nullptr || !mime->hasText()) {
            spice_main_channel_clipboard_selection_notify(main, selection, type, nullptr, 0);
            return FALSE;
        }

        QString text = mime->text();
        if (spice_main_channel_agent_test_capability(main, VD_AGENT_CAP_GUEST_LINEEND_CRLF)) {
            text.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
        }
        const QByteArray utf8 = text.toUtf8();
        spice_main_channel_clipboard_selection_notify(
            main, selection, type, reinterpret_cast<const guchar *>(utf8.constData()),
            static_cast<size_t>(utf8.size()));
        return TRUE;
    }

    SpiceUsbDeviceManager *usbManager = nullptr;
    QHash<quintptr, SpiceUsbDevice *> usbDeviceCache;

    QTimer *glibPumpTimer = nullptr;

    // ---- GObject 回调(必须是普通 C 函数指针,不能是成员函数/lambda-with-capture) ----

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

    // ---- 画面(display channel) ----
    //
    // 跟 inputs/cursor 一样,display channel 不是 SpiceSession 自动连的
    // (原本是靠 GTK 的 SpiceDisplay 控件在自己的 channel-new 回调里手动连
    // 的,这个纯 glib 程序没有 SpiceDisplay,见下面 onChannelNew() 里的
    // spice_channel_connect() 调用)。
    //
    // display-primary-create 给出 surface 的 format/width/height/stride，
    // 但这几个参数这里不需要单独存——spice_display_channel_get_primary()
    // 能一次性拿到全部信息，包括当前真正有效的 buffer 指针，没必要自己
    // 维护一份可能过时的副本。
    static void onDisplayPrimaryCreate(SpiceChannel *channel, gint format, gint width, gint height,
                                        gint stride, gint shmid, gpointer data, gpointer userData)
    {
        Q_UNUSED(format);
        Q_UNUSED(width);
        Q_UNUSED(height);
        Q_UNUSED(stride);
        Q_UNUSED(shmid);
        Q_UNUSED(data);
        auto *impl = static_cast<Impl *>(userData);
        impl->displayChannel = SPICE_DISPLAY_CHANNEL(channel);
        impl->displayDirty = true;
    }

    static void onDisplayPrimaryDestroy(SpiceChannel *channel, gpointer userData)
    {
        Q_UNUSED(channel);
        auto *impl = static_cast<Impl *>(userData);
        impl->displayChannel = nullptr;
        impl->displayDirty = false;
    }

    static void onDisplayInvalidate(SpiceChannel *channel, gint x, gint y, gint w, gint h,
                                     gpointer userData)
    {
        Q_UNUSED(channel);
        Q_UNUSED(x);
        Q_UNUSED(y);
        Q_UNUSED(w);
        Q_UNUSED(h);
        // 故意不看具体的脏矩形——见 displayFrameChanged() 信号的注释,每次
        // 都是重读整个 primary surface,不做增量,记下"有变化"就够了。
        static_cast<Impl *>(userData)->displayDirty = true;
    }

    static void onDisplayMark(SpiceChannel *channel, gboolean mark, gpointer userData)
    {
        Q_UNUSED(channel);
        if (mark) {
            static_cast<Impl *>(userData)->displayDirty = true;
        }
    }

    // 读取当前 primary surface 的完整像素内容,转成 QImage 发出去。
    // spice_display_channel_get_primary() 给的 SpiceDisplayPrimary::data
    // 指针指向 spice-client-glib 内部持有的 buffer,生命周期不受我们控制
    // (下一次画面更新就可能失效),必须在这里立刻深拷贝——跟 onCursorSet()
    // 里对 cursor rgba 数据的处理是同一个道理。
    void emitCurrentDisplayFrame()
    {
        if (displayChannel == nullptr) {
            return;
        }
        SpiceDisplayPrimary primary;
        if (!spice_display_channel_get_primary(SPICE_CHANNEL(displayChannel), 0, &primary)) {
            return;
        }
        if (primary.data == nullptr || primary.width <= 0 || primary.height <= 0) {
            return;
        }

        QImage::Format format = QImage::Format_Invalid;
        if (primary.format == SPICE_SURFACE_FMT_32_xRGB) {
            format = QImage::Format_RGB32;
        } else if (primary.format == SPICE_SURFACE_FMT_32_ARGB) {
            format = QImage::Format_ARGB32;
        } else {
            qWarning() << "[spiceclient] 不支持的 primary surface 格式:" << primary.format
                       << "(只处理 32_xRGB/32_ARGB,这是绝大多数虚拟机的默认格式)";
            return;
        }

        QImage frame(primary.data, primary.width, primary.height, primary.stride, format);
        frame = frame.copy();

        SpiceClient *pub = self;
        QMetaObject::invokeMethod(
            pub, [pub, frame]() { emit pub->displayFrameChanged(frame); }, Qt::QueuedConnection);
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
            // display_state 不主动置成 ENABLED 的话,updateDisplayResolution()
            // 组装出来的 MonitorsConfig 消息不会包含 display 0,虚拟机收到的
            // 是一条"没有任何显示器"的空配置——spice-gtk 自己的 SpiceDisplay
            // 控件是在显示区域"就绪"时调这个函数启用 display 0,这里补上
            // 等价调用。update=FALSE 是因为这时候还没有真实的分辨率数值。
            spice_main_channel_update_display_enabled(impl->mainChannel, 0, TRUE, FALSE);

            g_signal_connect(channel, "main-clipboard-selection-grab",
                             G_CALLBACK(Impl::onClipboardSelectionGrab), impl);
            g_signal_connect(channel, "main-clipboard-selection",
                             G_CALLBACK(Impl::onClipboardSelectionData), impl);
            g_signal_connect(channel, "main-clipboard-selection-release",
                             G_CALLBACK(Impl::onClipboardSelectionRelease), impl);
            g_signal_connect(channel, "main-clipboard-selection-request",
                             G_CALLBACK(Impl::onClipboardSelectionRequest), impl);
            g_signal_connect(channel, "notify::agent-connected",
                             G_CALLBACK(Impl::onAgentConnectedNotify), impl);
            g_signal_connect(channel, "notify::mouse-mode", G_CALLBACK(Impl::onMouseModeNotify),
                             impl);
        } else if (SPICE_IS_INPUTS_CHANNEL(channel)) {
            impl->inputsChannel = SPICE_INPUTS_CHANNEL(channel);
            spice_channel_connect(channel);
        } else if (SPICE_IS_DISPLAY_CHANNEL(channel)) {
            g_signal_connect(channel, "display-primary-create", G_CALLBACK(Impl::onDisplayPrimaryCreate),
                             impl);
            g_signal_connect(channel, "display-primary-destroy",
                             G_CALLBACK(Impl::onDisplayPrimaryDestroy), impl);
            g_signal_connect(channel, "display-invalidate", G_CALLBACK(Impl::onDisplayInvalidate),
                             impl);
            g_signal_connect(channel, "display-mark", G_CALLBACK(Impl::onDisplayMark), impl);
            // 首选视频编码（设置页"SPICE · 视频编码"）。这是**偏好**不是命令：
            // 服务端只在自己也支持时才会照办，不支持就继续用它原来那种，所以
            // 设了不代表一定生效，界面上不能拿它当"已启用 h264"来显示。
            {
                QSettings settings;
                const QString codec = settings.value(QStringLiteral("remoteDesktop/spiceVideoCodec"),
                                                      QStringLiteral("h264")).toString();
                const gint type = codec == QStringLiteral("vp8") ? SPICE_VIDEO_CODEC_TYPE_VP8
                                                                 : SPICE_VIDEO_CODEC_TYPE_H264;
                spice_display_channel_change_preferred_video_codec_type(channel, type);
            }
            spice_channel_connect(channel);
        } else if (SPICE_IS_CURSOR_CHANNEL(channel)) {
            g_signal_connect(channel, "cursor-set", G_CALLBACK(Impl::onCursorSet), impl);
            g_signal_connect(channel, "cursor-hide", G_CALLBACK(Impl::onCursorHide), impl);
            g_signal_connect(channel, "cursor-reset", G_CALLBACK(Impl::onCursorReset), impl);
            g_signal_connect(channel, "cursor-move", G_CALLBACK(Impl::onCursorMove), impl);
            spice_channel_connect(channel);
        } else if (SPICE_IS_WEBDAV_CHANNEL(channel)) {
            impl->webdavChannel = SPICE_WEBDAV_CHANNEL(channel);
            impl->tryConnectWebdavChannel();
        }
    }

    static void onCursorSet(SpiceChannel * /*channel*/, gint width, gint height, gint hotX,
                             gint hotY, gpointer rgba, gpointer userData)
    {
        auto *impl = static_cast<Impl *>(userData);
        if (rgba == nullptr || width <= 0 || height <= 0) {
            SpiceClient *pub = impl->self;
            QMetaObject::invokeMethod(pub, [pub]() { emit pub->cursorHidden(); },
                                       Qt::QueuedConnection);
            return;
        }
        QImage image(static_cast<const uchar *>(rgba), width, height, width * 4,
                     QImage::Format_RGBA8888);
        image = image.copy();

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
        if (SPICE_IS_DISPLAY_CHANNEL(channel) && impl->displayChannel == SPICE_DISPLAY_CHANNEL(channel)) {
            impl->displayChannel = nullptr;
            impl->displayDirty = false;
        }
        if (SPICE_IS_WEBDAV_CHANNEL(channel) && impl->webdavChannel == SPICE_WEBDAV_CHANNEL(channel)) {
            impl->webdavChannel = nullptr;
            impl->webdavConnectIssued = false;
            QMetaObject::invokeMethod(impl->self, [impl]() { emit impl->self->webdavChannelReady(false); },
                                       Qt::QueuedConnection);
        }
    }

    // ---- USB 重定向相关回调 ----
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
        const QString description = descC ? QString::fromUtf8(descC) : tr("USB 设备");
        const QString message =
            error != nullptr ? QString::fromUtf8(error->message) : tr("未知错误");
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

    // GLib 主循环桥接:定时 pump 一下 GLib 的默认 main context——
    // g_main_context_iteration(ctx, FALSE) 在没有待处理事件时几乎是零开销
    // 的一次 poll,8ms(~120Hz)间隔对 CPU 占用影响很小,换来键鼠转发的低
    // 延迟。同一个节拍顺带检查 d->displayDirty,有画面更新的话在这里统一
    // 发出去(见 Impl::emitCurrentDisplayFrame() 的注释)。更"正确"的做法是
    // 把 GMainContext 的 fd 通过 QSocketNotifier 接进 Qt 事件循环,避免
    // 轮询——留作后续优化项。
    d->glibPumpTimer = new QTimer(this);
    connect(d->glibPumpTimer, &QTimer::timeout, this, &SpiceClient::pumpGlibMainLoop);
    d->glibPumpTimer->start(8);

    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
            &SpiceClient::handleLocalClipboardChanged);
}

SpiceClient::~SpiceClient()
{
    // 必须先停掉这个定时器，再做其它任何清理——gdb 抓到过真实崩溃堆栈：
    // SIGSEGV 崩在 pumpGlibMainLoop() 里读 d->displayDirty 那行。
    // glibPumpTimer 是 Impl(d) 结构体里的一个字段，8ms 间隔持续跑，
    // 从来没人在析构时显式 stop() 过。C++ 的析构顺序是：先执行这个
    // 函数体、再按声明逆序析构成员变量(d 这个 unique_ptr 在这一步被
    // delete，Impl 连同 glibPumpTimer 这个指针字段所在的内存一起释放)、
    // 最后才轮到 QObject 基类处理子对象删除(glibPumpTimer 的 parent 是
    // this，属于这最后一步才真正被 delete 掉)。如果不在函数体一开始就
    // stop()——比如 disconnectFromHost() 内部那次 g_main_context_iteration()
    // 驱动的事件分发，恰好撞上定时器到期——就会在"d 已经析构、但
    // glibPumpTimer 这个 QObject 子对象还没被清理"这个窗口期里再触发
    // 一次 pumpGlibMainLoop()，这时候访问 this->d 是访问一个已经析构的
    // 成员变量，直接崩。这是个时序竞态，不是每次都必现——同时销毁多个
    // 协议会话(比如"关窗口，保留一个 SSH tab 到后台，同时断开
    // SPICE/VNC")事件压力更大，更容易把这个窗口撞实。
    if (d->glibPumpTimer != nullptr)
        d->glibPumpTimer->stop();
    disconnectFromHost();
}

void SpiceClient::pumpGlibMainLoop()
{
    // **每轮迭代之后都要确认自己还活着。** Linux 上 Qt 自己的事件循环
    // (QEventDispatcherGlib)就挂在 GLib 默认 context 上，这里迭代它会顺带分发
    // Qt 的投递事件——包括 deleteLater() 排下的延迟删除。关 tab 时
    // SessionWindow::closeSessionTab() 对会话调 deleteLater()，这次删除只要恰好落在
    // 下面的循环里执行，SpiceSession 连同作为子对象的本对象就在这个函数还没返回时
    // 析构完了，循环之后再读 d 就是释放后使用。
    //
    // 现象是"SPICE 点工具条的断开、确认之后程序崩溃"，时序敏感，不是每次都崩(点
    // tab 上的 × 也会撞上，只是概率低)。ASan 抓到的现场：释放栈是
    // pumpGlibMainLoop -> g_main_context_iteration -> sendPostedEvents ->
    // ~SpiceSession -> ~SpiceClient，非法读就在下面 d->displayDirty 那一行。
    // Windows 上 Qt 的事件走的是 Win32 消息队列，不经过这个 GLib context，撞不上。
    //
    // 删除是同步完成的：回到这里时对象已经彻底析构，QPointer 已经置空。
    const QPointer<SpiceClient> alive(this);
    GMainContext *ctx = g_main_context_default();
    while (g_main_context_pending(ctx)) {
        g_main_context_iteration(ctx, FALSE);
        if (!alive)
            return;
    }
    if (d->displayDirty) {
        d->displayDirty = false;
        d->emitCurrentDisplayFrame();
    }
}

void SpiceClient::handleLocalClipboardChanged()
{
    if (d->applyingRemoteClipboard) {
        return;
    }
    if (!d->mainChannel) {
        return;
    }
    // 本机 -> 远端：本机剪贴板变了，告诉远端"我有新东西"。
    if (!clipboardpolicy::allowLocalToRemote()) {
        return;
    }

    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (mime == nullptr || !mime->hasText()) {
        spice_main_channel_clipboard_selection_release(d->mainChannel,
                                                        VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD);
        return;
    }

    guint32 types[] = {VD_AGENT_CLIPBOARD_UTF8_TEXT};
    spice_main_channel_clipboard_selection_grab(d->mainChannel, VD_AGENT_CLIPBOARD_SELECTION_CLIPBOARD,
                                                types, 1);
}

void SpiceClient::connectToHost(const ConnectParams &params)
{
    if (d->session) {
        disconnectFromHost();
    }

    // 代理不可用的情况在**建 session 之前**就拦下来——报错信息直接发出去，
    // 不留下一个半成品 session。
    if (params.proxy.isEnabled()) {
        const QString problem = spiceProxyProblem(params.proxy, params.proxyPassword);
        if (!problem.isEmpty()) {
            emit errorOccurred(problem);
            return;
        }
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

    // 代理：spice-gtk 在传输层完成，每个通道的连接都会自己走代理，不需要
    // 我们逐通道处理（见文件开头那一段注释）。
    if (params.proxy.isEnabled()) {
        const QByteArray uri = spiceProxyUri(params.proxy, params.proxyPassword).toUtf8();
        g_object_set(d->session, "proxy", uri.constData(), NULL);
        qInfo() << "[spiceclient] 经 HTTP 代理连接:" << params.proxy.describe();
    }

    g_signal_connect(d->session, "channel-new", G_CALLBACK(Impl::onChannelNew), d.get());
    g_signal_connect(d->session, "channel-destroy", G_CALLBACK(Impl::onChannelDestroy), d.get());

    // USB 重定向策略（设置页"SPICE · USB 重定向"）：
    //   关闭  会话层直接关掉 usbredir 通道，设备管理器拿不到，也不会有任何
    //         设备被转发过去
    //   询问  默认。通道开着，但要用户自己在 USB 对话框里点"重定向"
    //   自动  设备一插上就自动转过去（spice-gtk 的 auto-connect）
    const QString usbPolicy =
        QSettings().value(QStringLiteral("remoteDesktop/spiceUsbPolicy"), QStringLiteral("ask")).toString();
    const bool usbEnabled = usbPolicy != QStringLiteral("off");
    g_object_set(d->session, "enable-usbredir", usbEnabled, NULL);

    GError *usbErr = nullptr;
    // 策略是"关闭"时**根本不去取设备管理器**。只把 session 的
    // enable-usbredir 关掉是不够的：spice-gtk 照样会把管理器对象给你，于是
    // isUsbRedirectionAvailable() 还是 true，USB 对话框照开、照列设备，用户
    // 点了"重定向"却什么也不会发生（实测过）。管理器留空，上层那一串"可不
    // 可用"的判断才会一致地说不可用。
    d->usbManager = usbEnabled ? spice_usb_device_manager_get(d->session, &usbErr) : nullptr;
    if (!usbEnabled) {
        qDebug() << "[spiceclient] USB 重定向已按设置关闭";
    } else if (d->usbManager == nullptr) {
        qDebug() << "[spiceclient] USB 重定向不可用:"
                  << (usbErr != nullptr ? usbErr->message : tr("未知原因"));
    } else {
        g_signal_connect(d->usbManager, "device-added", G_CALLBACK(Impl::onUsbDeviceAdded), d.get());
        g_signal_connect(d->usbManager, "device-removed", G_CALLBACK(Impl::onUsbDeviceRemoved),
                          d.get());
        g_signal_connect(d->usbManager, "device-error", G_CALLBACK(Impl::onUsbDeviceError), d.get());
        g_object_set(d->usbManager, "auto-connect", usbPolicy == QStringLiteral("auto"), NULL);
    }
    if (usbErr != nullptr) {
        g_error_free(usbErr);
    }

    d->wantWebdavChannel = !params.sharedDirectory.isEmpty();
    g_object_set(d->session, "shared-dir",
                 params.sharedDirectory.isEmpty() ? "" : params.sharedDirectory.toUtf8().constData(),
                 NULL);
    g_object_set(d->session, "share-dir-ro", params.sharedDirectoryReadOnly ? TRUE : FALSE, NULL);
    d->tryConnectWebdavChannel();

    if (!spice_session_connect(d->session)) {
        emit errorOccurred(tr("spice_session_connect() 直接返回失败(参数不对或会话已在连接中)"));
    }
}

void SpiceClient::disconnectFromHost()
{
    if (!d->session) {
        return;
    }

    // 断开我们自己直接挂在 session/usbManager 上的信号(channel-new/
    // channel-destroy/USB 那三个)——下面 pump 主循环那一步给库内部收尾
    // 工作让路的时候，不希望这几个回调被顺带触发、去访问已经开始清空的
    // Impl 状态。这不是穷举式的(挂在具体某个 channel 对象上的信号，比如
    // display-*/cursor-*，没有在这里逐个断开)，但那些回调本来就已经是
    // "读到什么就转发什么、不假设 session 还有效"的写法，真正需要提前
    // 让路的是下面这一步。
    g_signal_handlers_disconnect_by_data(d->session, d.get());
    if (d->usbManager != nullptr) {
        g_signal_handlers_disconnect_by_data(d->usbManager, d.get());
    }

    for (SpiceUsbDevice *dev : d->usbDeviceCache) {
        g_boxed_free(SPICE_TYPE_USB_DEVICE, dev);
    }
    d->usbDeviceCache.clear();
    d->usbManager = nullptr;

    spice_session_disconnect(d->session);
    // spice_session_disconnect() 对各 channel 的关闭涉及 socket/GIO 层面的
    // 收尾，不保证完全同步完成——直接紧接着 g_object_unref() 有可能在库
    // 内部还有异步收尾工作排在 GLib 主循环队列里、引用着这个 session/它
    // 名下的 channel 时就把这块内存释放掉。这里在真正 unref 之前先手动把
    // 当前已经排上号的事件跑完一轮，尽量降低这个竞争窗口。
    //
    // 这是实测"点悬浮工具条的断开按钮，整个程序直接退出(疑似崩溃)"之后
    // 按 GObject 生命周期管理的常见陷阱推断加的防御性修复——手上没有直接
    // 的崩溃堆栈可对照，如果这个问题还复现，需要用 gdb 抓一次真实堆栈才能
    // 确认根因是不是在这里。
    //
    // 这一轮迭代同样会分发 Qt 的投递事件，本对象可能在里面被删掉，理由和防法
    // 见 pumpGlibMainLoop() 开头的注释。被删的话析构函数里那次 disconnectFromHost()
    // 已经把 session 收拾完了，这里直接返回，不能再碰 d。
    // (从析构函数里调进来时 alive 一直有效：QPointer 要到 ~QObject 才置空。)
    const QPointer<SpiceClient> alive(this);
    GMainContext *ctx = g_main_context_default();
    while (g_main_context_pending(ctx)) {
        g_main_context_iteration(ctx, FALSE);
        if (!alive)
            return;
    }
    g_object_unref(d->session);
    d->session = nullptr;
    d->mainChannel = nullptr;
    d->inputsChannel = nullptr;
    d->displayChannel = nullptr;
    d->displayDirty = false;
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
        return;
    }
    g_object_set(d->session, "shared-dir", localPath.isEmpty() ? "" : localPath.toUtf8().constData(),
                 NULL);
    g_object_set(d->session, "share-dir-ro", readOnly ? TRUE : FALSE, NULL);
    d->wantWebdavChannel = !localPath.isEmpty();

    if (d->webdavChannel != nullptr && d->webdavConnectIssued) {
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
    spice_main_channel_update_display(d->mainChannel, 0, 0, 0, width, height, TRUE);
}

void SpiceClient::flushDisplayResolution()
{
    if (!d->mainChannel) {
        return;
    }
    spice_main_channel_send_monitor_config(d->mainChannel);
}

void SpiceClient::sendMousePosition(int x, int y, int width, int height, int buttonMask)
{
    Q_UNUSED(width);
    Q_UNUSED(height);
    if (!d->inputsChannel) {
        return;
    }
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

void *SpiceClient::debugSessionHandle() const
{
    return d->session;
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

    for (SpiceUsbDevice *dev : d->usbDeviceCache) {
        g_boxed_free(SPICE_TYPE_USB_DEVICE, dev);
    }
    d->usbDeviceCache.clear();

    GPtrArray *devices = spice_usb_device_manager_get_devices(d->usbManager);
    if (devices != nullptr) {
        for (guint i = 0; i < devices->len; ++i) {
            auto *dev = static_cast<SpiceUsbDevice *>(g_ptr_array_index(devices, i));
            auto *ownedDev = static_cast<SpiceUsbDevice *>(g_boxed_copy(SPICE_TYPE_USB_DEVICE, dev));
            const quintptr handle = reinterpret_cast<quintptr>(ownedDev);
            d->usbDeviceCache.insert(handle, ownedDev);

            UsbDeviceInfo info;
            info.handle = handle;
            gchar *descC = spice_usb_device_get_description(dev, nullptr);
            info.description =
                descC != nullptr ? QString::fromUtf8(descC) : tr("未知 USB 设备");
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
        return;
    }
    SpiceUsbDevice *dev = it.value();

    GError *canRedirectErr = nullptr;
    if (!spice_usb_device_manager_can_redirect_device(d->usbManager, dev, &canRedirectErr)) {
        const QString message = canRedirectErr != nullptr
                                    ? QString::fromUtf8(canRedirectErr->message)
                                    : tr("虚拟机侧没有空闲的 USB 重定向通道");
        if (canRedirectErr != nullptr) {
            g_error_free(canRedirectErr);
        }
        gchar *descC = spice_usb_device_get_description(dev, nullptr);
        const QString description =
            descC != nullptr ? QString::fromUtf8(descC) : tr("USB 设备");
        g_free(descC);
        emit usbDeviceError(description, message);
        return;
    }

    gchar *descC = spice_usb_device_get_description(dev, nullptr);
    auto *ctx = new Impl::UsbAsyncCtx{
        QPointer<SpiceClient>(this),
        descC != nullptr ? QString::fromUtf8(descC) : tr("USB 设备")};
    g_free(descC);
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
        return;
    }
    SpiceUsbDevice *dev = it.value();

    gchar *descC = spice_usb_device_get_description(dev, nullptr);
    auto *ctx = new Impl::UsbAsyncCtx{
        QPointer<SpiceClient>(this),
        descC != nullptr ? QString::fromUtf8(descC) : tr("USB 设备")};
    g_free(descC);
    spice_usb_device_manager_disconnect_device_async(d->usbManager, dev, nullptr,
                                                      Impl::onUsbDisconnectFinished, ctx);
}
