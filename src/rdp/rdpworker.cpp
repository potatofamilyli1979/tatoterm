#include "rdp/rdpworker.h"

#include "rdp/rdpclipboard.h"
#include "remotedisplay/clipboardpolicy.h"

#include <freerdp/channels/channels.h>
#include <freerdp/error.h>
#include <freerdp/channels/cliprdr.h>
#include <freerdp/utils/cliprdr_utils.h>
#include <winpr/shell.h>
#include <QGuiApplication>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUuid>

#include <QMutexLocker>
#include <QSettings>

#include <freerdp/addin.h>
#include <freerdp/client.h>
#include <freerdp/event.h>
#include <freerdp/gdi/gfx.h>
#include <freerdp/client/channels.h>
#include <freerdp/client/cmdline.h>

#include <freerdp/codec/color.h>
#include <freerdp/settings.h>

namespace
{
// 自定义剪贴板格式 ID。file descriptor 的 ID 只要本客户端/服务端一致即可；
// 选一个不与标准 CF_* 冲突的高位值。
constexpr UINT32 kFileGroupDescriptorFormatId = 0xC000;
constexpr char kFileGroupDescriptorName[] = "FileGroupDescriptorW";
// 规范里 ANSI 版叫 FileGroupDescriptor（没有 W）。个别服务端/中间件发的是这个。
constexpr char kFileGroupDescriptorAnsiName[] = "FileGroupDescriptor";

// freerdp_new() 支持"客户端自定义 context 结构体"这个机制(见
// freerdp.h 里 rdp_freerdp::context 字段的文档注释)：把 instance->ContextSize
// 设成自己这个结构体的大小(要求 rdpContext 是第一个成员)，freerdp_context_new()
// 就会按这个大小分配、返回的 instance->context 实际指向的就是这个结构体，
// 回调里把 rdpContext* 往回强转成这个类型就能取到 worker 指针——比
// VncWorker 那种额外 rfbClientSetClientData()/tag 指针的做法更贴合库自己
// 设计的机制，不需要自己另外维护一份关联表。
struct RdpClientContext
{
    // **第一个成员必须是 rdpClientContext，不能是裸的 rdpContext。**
    // FreeRDP 的公共客户端层（freerdp_client_OnChannelConnectedEventHandler
    // 那一套）把 context 当 rdpClientContext 用，往里面存各通道的接口指针。
    // 层次对不上的话通道全部初始化不起来——实测表现是：能连、有画面，但
    // rdpdr/rdpsnd/rdpgfx **一行日志都没有**（拿 sdl-freerdp 同参数对比，
    // 它有 142 行），音频、驱动器重定向、GFX 全部静默失效。
    rdpClientContext common;
    RdpWorker *worker = nullptr;
};

RdpWorker *workerFromContext(rdpContext *context)
{
    return context != nullptr ? reinterpret_cast<RdpClientContext *>(context)->worker : nullptr;
}

// 同一个"结构体扩展"手法用在指针形状对象上——graphics_register_pointer()
// 注册的"原型"决定了 Pointer_Alloc() 实际分配的字节数(按 rdpPointer::size
// 字段)，所以这里定义一个把 rdpPointer 塞在第一个成员的扩展结构体，
// 附带一个解码好的 QImage*：New 回调里解码一次存进来，Set 回调直接拿去用，
// Free 回调释放，不需要每次 Set 都重新解码 XOR/AND 掩码。
struct RdpPointerInstance
{
    rdpPointer pointer; // 必须是第一个成员，见上面注释
    QImage *image = nullptr;
};
} // namespace

RdpWorker::RdpWorker(ConnectParams params, QObject *parent) : QThread(parent), m_params(std::move(params))
{
    // 跨线程信号直接传 QImage 需要注册；QStringList 是 Qt 内建元类型。
    qRegisterMetaType<QImage>("QImage");
}

RdpWorker::~RdpWorker()
{
    // run() 的每一条退出路径都会自己做完整清理(gdi_free/freerdp_disconnect/
    // freerdp_context_free/freerdp_free)，这里不需要兜底——跟 VncWorker
    // 的析构函数不同，是因为 FreeRDP 没有"rfbInitClient 失败自己清理、
    // 调用方绝不能再清理一次"这种 double-free 陷阱，run() 内部的清理路径
    // 本身就是完备的，析构时线程要么还没 start()、要么已经通过
    // VncClient::disconnectFromHost() 同款的 requestStop()+wait() 确认退出。
}

void RdpWorker::requestStop()
{
    m_stopRequested.store(true);
    // 见头文件里 m_context 的注释：如果 freerdp_connect() 正卡在阻塞握手里，
    // 光设标记没用，必须主动唤醒它。freerdp_abort_connect_context() 对
    // "context 还没创建"(nullptr)和"已经连接完成、正在消息循环里"两种
    // 情况调用都是安全的(后一种情况下这次调用相当于没有额外效果，循环本身
    // 靠 m_stopRequested 退出)。
    if (rdpContext *ctx = m_context.load())
        freerdp_abort_connect_context(ctx);
}

void RdpWorker::queueMouseEvent(quint16 flags, quint16 x, quint16 y)
{
    QMutexLocker locker(&m_inputMutex);
    PendingInputEvent ev;
    ev.isKey = false;
    ev.mouse = PendingMouseEvent{flags, x, y};
    m_pendingInput.append(ev);
}

void RdpWorker::queueKeyEvent(quint32 rdpScancode, bool down)
{
    QMutexLocker locker(&m_inputMutex);
    PendingInputEvent ev;
    ev.isKey = true;
    ev.key = PendingKeyEvent{rdpScancode, down};
    m_pendingInput.append(ev);
}

void RdpWorker::drainPendingInput(rdpContext *context)
{
    if (context == nullptr || context->input == nullptr)
        return;

    QMutexLocker locker(&m_inputMutex);
    QList<PendingInputEvent> events;
    events.swap(m_pendingInput);
    locker.unlock();

    // 跟 VncWorker::drainPendingInput() 一样的理由：调库函数(涉及 socket
    // 写)的时候不持锁，只在"把队列搬空"这一步持锁。
    for (const PendingInputEvent &ev : events) {
        if (ev.isKey)
            freerdp_input_send_keyboard_event_ex(context->input, ev.key.down ? TRUE : FALSE, FALSE,
                                                  ev.key.scancode);
        else
            freerdp_input_send_mouse_event(context->input, ev.mouse.flags, ev.mouse.x, ev.mouse.y);
    }
}

// 设置页"远程桌面 · RDP"那几项。全局默认，现读 QSettings——跟色深那处同样的
// 理由，不为几个 bool 把 RdpConnectParams/RdpClient::ConnectParams 两层 struct
// 都加字段。
//
// **必须在 freerdp_connect() 之前调**：这些全都是握手时随 client core data
// 一起发出去的能力位，连上之后再改没有任何作用。
void RdpWorker::applyUserSettings(freerdp *instance, rdpSettings *settings)
{
    Q_UNUSED(instance);
    QSettings prefs;

    // ── 网络质量 ──
    // freerdp_set_connection_type() 不只是写一个字段：它会按档位把一整组
    // 性能标志（墙纸、主题、字体平滑、桌面合成、全窗口拖动…）一起设好，跟
    // xfreerdp /network:lan 是同一条路。所以它必须排在字体平滑/桌面合成
    // **前面**，否则那两项会被这里覆盖掉。
    const QString network =
        prefs.value(QStringLiteral("remoteDesktop/rdpNetwork"), QStringLiteral("auto")).toString();
    UINT32 connectionType = CONNECTION_TYPE_AUTODETECT;
    if (network == QStringLiteral("lan"))
        connectionType = CONNECTION_TYPE_LAN;
    else if (network == QStringLiteral("wan"))
        connectionType = CONNECTION_TYPE_WAN;
    if (!freerdp_set_connection_type(settings, connectionType))
        qWarning() << "[rdpworker] 设置网络质量档位失败";
    // "自动"这一档还要真的让库去测带宽，否则 AUTODETECT 只是个声明。
    freerdp_settings_set_bool(settings, FreeRDP_NetworkAutoDetect,
                               connectionType == CONNECTION_TYPE_AUTODETECT);

    // ── 字体平滑 / 桌面合成 ──（顺序见上）
    freerdp_settings_set_bool(
        settings, FreeRDP_AllowFontSmoothing,
        prefs.value(QStringLiteral("remoteDesktop/rdpFontSmoothing"), true).toBool());
    freerdp_settings_set_bool(
        settings, FreeRDP_AllowDesktopComposition,
        prefs.value(QStringLiteral("remoteDesktop/rdpDesktopComposition"), false).toBool());
    // PerformanceFlags 会在 info.c 发 Client Info 时由 AllowFontSmoothing 等
    // 布尔位重新生成；先算一次并记录，方便确认这个选项有没有真的进连接。
    freerdp_performance_flags_make(settings);
    qInfo() << "[rdpworker] RDP 字体平滑 AllowFontSmoothing="
            << freerdp_settings_get_bool(settings, FreeRDP_AllowFontSmoothing)
            << "PerformanceFlags=0x" + QString::number(
                   freerdp_settings_get_uint32(settings, FreeRDP_PerformanceFlags), 16)
            << "network=" << network;

    // ── 图形管线（GFX）──
    // 原来这里硬编码 SupportGraphicsPipeline=FALSE，服务端退回传统
    // bitmap/surface-bits 路径。用户实测 xfreerdp 的 /gfx:RFX 画质明显好过
    // 默认路径，所以接上并**默认用 RemoteFX**。
    //
    // 接 GFX 光设这个开关不够：还要订阅 ChannelConnected 事件，在 rdpgfx
    // 通道连上时驱动 gdi_graphics_pipeline_init()。FreeRDP 自带的
    // freerdp_client_OnChannelConnectedEventHandler() 就是干这个的（rdpgfx、
    // rdpsnd、cliprdr 那一整套都在里面），订阅它即可，不用自己写分发。
    // 订阅动作在 run() 里 context 建好之后做。
    //
    // 服务端不支持 GFX 时会正常退回老路径，不需要我们兜底。
    const QString gfx = prefs.value(QStringLiteral("remoteDesktop/rdpGfx"), QStringLiteral("rfx")).toString();
    const bool gfxOn = gfx != QStringLiteral("off");
    freerdp_settings_set_bool(settings, FreeRDP_SupportGraphicsPipeline, gfxOn);
    // Display Control 动态分辨率：全屏时由 RdpSession 发新的物理尺寸和
    // DesktopScaleFactor（Windows 8.1+ 支持；老服务端会忽略）。
    freerdp_settings_set_bool(settings, FreeRDP_SupportDisplayControl, TRUE);
    freerdp_settings_set_bool(settings, FreeRDP_DynamicResolutionUpdate, TRUE);
    qInfo() << "[rdpworker] Display Control 设置 SupportDisplayControl="
            << freerdp_settings_get_bool(settings, FreeRDP_SupportDisplayControl)
            << "DynamicResolutionUpdate="
            << freerdp_settings_get_bool(settings, FreeRDP_DynamicResolutionUpdate);
    if (gfxOn) {
        const bool h264 = gfx == QStringLiteral("h264");
        // /gfx:RFX 对应的就是这三个：开 RemoteFX、关掉 H.264 那两档。
        freerdp_settings_set_bool(settings, FreeRDP_RemoteFxCodec, !h264);
        freerdp_settings_set_bool(settings, FreeRDP_GfxH264, h264);
        freerdp_settings_set_bool(settings, FreeRDP_GfxAVC444, h264);
        freerdp_settings_set_bool(settings, FreeRDP_GfxAVC444v2, h264);
        // 小缓存：我们不做磁盘持久缓存，给服务端一个诚实的声明。
        freerdp_settings_set_bool(settings, FreeRDP_GfxSmallCache, TRUE);
    }

    // ── 音频 ──
    // 分两个方向，是两条完全不同的通道，不是一个开关：
    //   远程音频  rdpsnd —— 远端电脑发出的声音，传回来在**本机**喇叭放。
    //             这是"远程桌面有没有声音"这件事，默认开。
    //   本地音频  audin —— 本机麦克风采到的声音，传给**远端**。默认关，
    //             开着等于把麦克风交给远端机器，得是用户明确选的。
    //
    // **显式指定后端子系统**。不指定的话 rdpsnd 要自己按内建顺序去猜一个能用的，
    // 实测那条路在 Linux 上没出声。
    //
    // 后端按平台选：Linux 是 PulseAudio(sys:pulse)，Windows 是 winmm(vcpkg 的
    // freerdp 显式关掉了 pulse/alsa/oss，winmm 是 Windows 上默认编进的后端)。
    // Windows 上照搬 sys:pulse 不会让连接失败(通道加载失败只降级，见
    // handlePreConnect())，但远程音频会静默失效，只在日志里留一条警告。
#ifdef Q_OS_WIN
    static constexpr const char *kAudioSubsystem = "sys:winmm";
#else
    static constexpr const char *kAudioSubsystem = "sys:pulse";
#endif
    const bool audioOut = prefs.value(QStringLiteral("remoteDesktop/rdpAudioOut"), true).toBool();
    freerdp_settings_set_bool(settings, FreeRDP_AudioPlayback, audioOut);
    if (audioOut) {
        const char *params[] = {"rdpsnd", kAudioSubsystem};
        if (!freerdp_client_add_static_channel(settings, 2, params))
            qWarning() << "[rdpworker] rdpsnd 通道挂载失败，远程音频不会生效";
    }

    const bool audioIn = prefs.value(QStringLiteral("remoteDesktop/rdpAudioIn"), false).toBool();
    freerdp_settings_set_bool(settings, FreeRDP_AudioCapture, audioIn);
    if (audioIn) {
        const char *params[] = {"audin", kAudioSubsystem};
        if (!freerdp_client_add_dynamic_channel(settings, 2, params))
            qWarning() << "[rdpworker] audin 通道挂载失败，本地音频不会生效";
    }

    // ── 剪贴板 ──
    // FreeRDP 的 cliprdr 是协议通道，本机剪贴板读写由下面的回调桥接；
    // 两个方向都关时干脆不挂通道，避免让远端看到一个空剪贴板。
    const bool clipboard = clipboardpolicy::allowLocalToRemote() || clipboardpolicy::allowRemoteToLocal();
    freerdp_settings_set_bool(settings, FreeRDP_RedirectClipboard, clipboard);
    if (clipboard) {
        const char *params[] = {"cliprdr"};
        if (!freerdp_client_add_static_channel(settings, 1, params))
            qWarning() << "[rdpworker] cliprdr 通道挂载失败，RDP 剪贴板不会生效";
    }

    // ── 驱动器重定向 ──
    // 共享哪个目录由用户在设置页选，**不默认共享家目录**——把整个家目录暴露
    // 给一台远程 Windows 是个有后果的默认值，必须是用户自己点过的。没选目录
    // 时即使开关是开的也不启用。
    const QString drivePath = prefs.value(QStringLiteral("remoteDesktop/rdpDrivePath")).toString();
    const bool drive =
        prefs.value(QStringLiteral("remoteDesktop/rdpDrive"), false).toBool() && !drivePath.isEmpty();
    freerdp_settings_set_bool(settings, FreeRDP_DeviceRedirection, drive);
    // **绝不要设 FreeRDP_RedirectDrives。** 它会让 FreeRDP 额外挂一个
    // "media" 热插拔设备，把本机**所有已挂载卷**都共享给远端——实测日志里
    // 除了用户选的那个目录，还多出了 gvfs 和一块外置 SSD。用户只选了一个
    // 目录，多share出去的每一个卷都是他没同意过的。只加下面那个具体设备。
    freerdp_settings_set_bool(settings, FreeRDP_RedirectDrives, FALSE);
    if (drive) {
        // Windows 上转成反斜杠：设置页的文件对话框给的是 "C:/Users/..." 这种 Qt 风格
        // 路径，FreeRDP 的 drive 通道在 Windows 上直接把它交给 Win32 文件 API。
        const QByteArray pathUtf8 = QDir::toNativeSeparators(drivePath).toUtf8();
        // 参数顺序就是 xfreerdp /drive:name,path 那一套：类型、盘符名、本地路径。
        const char *params[] = {"drive", "TatoTerm", pathUtf8.constData()};
        if (!freerdp_client_add_device_channel(settings, 3, params))
            qWarning() << "[rdpworker] drive 通道挂载失败，驱动器重定向不会生效";
    }
}

void RdpWorker::configureClipboard(CliprdrClientContext *clip)
{
    if (clip == nullptr)
        return;
    m_cliprdr.store(clip);
    clip->custom = this;
    clip->MonitorReady = &RdpWorker::handleClipboardMonitorReady;
    clip->ServerCapabilities = &RdpWorker::handleClipboardServerCapabilities;
    clip->ServerFormatList = &RdpWorker::handleClipboardServerFormatList;
    clip->ServerFormatListResponse = &RdpWorker::handleClipboardServerFormatListResponse;
    clip->ServerFormatDataRequest = &RdpWorker::handleClipboardServerFormatDataRequest;
    clip->ServerFormatDataResponse = &RdpWorker::handleClipboardServerFormatDataResponse;
    clip->ServerFileContentsRequest = &RdpWorker::handleClipboardServerFileContentsRequest;
    clip->ServerFileContentsResponse = &RdpWorker::handleClipboardServerFileContentsResponse;
    qInfo() << "[rdpworker] cliprdr 通道已挂载（RDP 剪贴板可用）"
            << "caps=" << (clip->ClientCapabilities != nullptr)
            << "list=" << (clip->ClientFormatList != nullptr)
            << "resp=" << (clip->ClientFormatDataResponse != nullptr);
}

void RdpWorker::handleChannelConnected(void *context, const ChannelConnectedEventArgs *e)
{
    if (context == nullptr || e == nullptr || e->name == nullptr)
        return;
    auto *worker = workerFromContext(static_cast<rdpContext *>(context));
    if (worker == nullptr)
        return;
    qInfo() << "[rdpworker] 通道已连接:" << e->name;
    if (strcmp(e->name, CLIPRDR_SVC_CHANNEL_NAME) == 0) {
        worker->configureClipboard(static_cast<CliprdrClientContext *>(e->pInterface));
        return;
    }
    if (strcmp(e->name, DISP_DVC_CHANNEL_NAME) == 0 || strcmp(e->name, DISP_CHANNEL_NAME) == 0) {
        auto *disp = static_cast<DispClientContext *>(e->pInterface);
        if (disp != nullptr) {
            disp->custom = worker;
            disp->DisplayControlCaps = &RdpWorker::handleDisplayControlCaps;
            worker->m_disp.store(disp);
            qInfo() << "[rdpworker] Display Control 通道已挂载（动态分辨率可用）";
        }
    }
}

UINT RdpWorker::handleDisplayControlCaps(DispClientContext *context, UINT32 maxNumMonitors,
                                           UINT32 maxMonitorAreaFactorA, UINT32 maxMonitorAreaFactorB)
{
    Q_UNUSED(maxNumMonitors);
    Q_UNUSED(maxMonitorAreaFactorA);
    Q_UNUSED(maxMonitorAreaFactorB);
    auto *worker = context != nullptr ? static_cast<RdpWorker *>(context->custom) : nullptr;
    if (worker != nullptr)
        worker->m_dispCapsSeen.store(true);
    qInfo() << "[rdpworker] Display Control Caps 已收到";
    return CHANNEL_RC_OK;
}

void RdpWorker::requestDesktopSize(int width, int height, int scaleFactor)
{
    if (width <= 0 || height <= 0)
        return;
    QMutexLocker lock(&m_displaySizeMutex);
    m_requestedDesktopWidth = width;
    m_requestedDesktopHeight = height;
    m_requestedDesktopScale = qBound(100, scaleFactor, 500);
    m_desktopSizePending = true;
}

void RdpWorker::applyPendingDesktopSize()
{
    auto *disp = m_disp.load();
    if (disp == nullptr || disp->SendMonitorLayout == nullptr || !m_dispCapsSeen.load())
        return;
    int width = 0, height = 0, scale = 100;
    {
        QMutexLocker lock(&m_displaySizeMutex);
        if (!m_desktopSizePending)
            return;
        width = m_requestedDesktopWidth;
        height = m_requestedDesktopHeight;
        scale = m_requestedDesktopScale;
        m_desktopSizePending = false;
    }
    DISPLAY_CONTROL_MONITOR_LAYOUT layout = {};
    layout.Flags = DISPLAY_CONTROL_MONITOR_PRIMARY;
    layout.Width = static_cast<UINT32>(width);
    layout.Height = static_cast<UINT32>(height);
    layout.Orientation = 0;
    layout.DesktopScaleFactor = static_cast<UINT32>(scale);
    layout.DeviceScaleFactor = static_cast<UINT32>(scale);
    layout.PhysicalWidth = static_cast<UINT32>(qRound(width / 96.0 * 25.4));
    layout.PhysicalHeight = static_cast<UINT32>(qRound(height / 96.0 * 25.4));
    const UINT rc = disp->SendMonitorLayout(disp, 1, &layout);
    qInfo() << "[rdpworker] 请求远端桌面尺寸" << width << "x" << height << "scale" << scale
            << "result" << rc;
}

void RdpWorker::queueClipboardText(const QString &text)
{
    {
        QMutexLocker locker(&m_clipboardMutex);
        if (m_localClipboardText == text && m_localClipboardImage.isNull())
            return;
        m_localClipboardText = text;
        m_localClipboardImage = QImage();
        m_localClipboardFiles.clear();
    }
    m_clipboardDirty.store(true);
}

void RdpWorker::queueClipboardFiles(const QStringList &paths)
{
    QList<LocalFile> files;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.isFile() || !info.isReadable())
            continue;
        LocalFile file;
        file.path = info.absoluteFilePath();
        file.name = info.fileName();
        file.size = info.size();
        if (!file.name.isEmpty())
            files.append(file);
    }
    if (files.isEmpty())
        return;
    {
        QMutexLocker locker(&m_clipboardMutex);
        m_localClipboardText.clear();
        m_localClipboardImage = QImage();
        m_localClipboardFiles = files;
    }
    m_clipboardDirty.store(true);
}

void RdpWorker::queueClipboardImage(const QImage &image)
{
    if (image.isNull())
        return;
    {
        QMutexLocker locker(&m_clipboardMutex);
        m_localClipboardText.clear();
        m_localClipboardFiles.clear();
        m_localClipboardImage = image.copy();
    }
    m_clipboardDirty.store(true);
}

void RdpWorker::queueUnicodeText(const QString &text)
{
    if (text.isEmpty())
        return;
    QMutexLocker locker(&m_unicodeMutex);
    m_pendingUnicodeText += text;
}

void RdpWorker::drainPendingUnicodeText(rdpContext *context)
{
    QString text;
    {
        QMutexLocker locker(&m_unicodeMutex);
        if (m_pendingUnicodeText.isEmpty())
            return;
        text = m_pendingUnicodeText;
        m_pendingUnicodeText.clear();
    }
    if (context == nullptr || context->input == nullptr)
        return;
    rdpInput *input = context->input;
    for (QChar ch : text) {
        if (ch == QLatin1Char('\r'))
            continue; // CRLF 只发一个 Enter
        if (ch == QLatin1Char('\n') || ch == QLatin1Char('\t')) {
            const UINT8 scancode = ch == QLatin1Char('\n') ? 0x1C : 0x0F;
            freerdp_input_send_keyboard_event(input, KBD_FLAGS_DOWN, scancode);
            freerdp_input_send_keyboard_event(input, KBD_FLAGS_RELEASE, scancode);
            continue;
        }
        freerdp_input_send_unicode_keyboard_event(input, 0, ch.unicode());
        freerdp_input_send_unicode_keyboard_event(input, KBD_FLAGS_RELEASE, ch.unicode());
    }
    qInfo() << "[rdpworker] 手动发送本机文本，字符数" << text.size();
}

QString RdpWorker::localClipboardText() const
{
    QMutexLocker locker(&m_clipboardMutex);
    return m_localClipboardText;
}

QImage RdpWorker::localClipboardImage() const
{
    QMutexLocker locker(&m_clipboardMutex);
    return m_localClipboardImage;
}

QList<RdpWorker::LocalFile> RdpWorker::localClipboardFiles() const
{
    QMutexLocker locker(&m_clipboardMutex);
    return m_localClipboardFiles;
}

QByteArray RdpWorker::encodeLocalFileList() const
{
    const QList<LocalFile> files = localClipboardFiles();
    if (files.isEmpty())
        return {};
    QVector<FILEDESCRIPTORW> descriptors(files.size());
    for (int i = 0; i < files.size(); ++i) {
        FILEDESCRIPTORW &d = descriptors[i];
        std::memset(&d, 0, sizeof(d));
        d.dwFlags = FD_ATTRIBUTES | FD_FILESIZE | FD_PROGRESSUI;
        d.dwFileAttributes = 0x80; // FILE_ATTRIBUTE_NORMAL
        d.nFileSizeHigh = static_cast<DWORD>((files.at(i).size >> 32) & 0xffffffff);
        d.nFileSizeLow = static_cast<DWORD>(files.at(i).size & 0xffffffff);
        const QString name = files.at(i).name;
        const int count = qMin(name.size(), 259);
        for (int j = 0; j < count; ++j)
            d.cFileName[j] = static_cast<WCHAR>(name.at(j).unicode());
        d.cFileName[count] = 0;
    }
    BYTE *data = nullptr;
    UINT32 length = 0;
    const UINT result = cliprdr_serialize_file_list_ex(
        CB_STREAM_FILECLIP_ENABLED, descriptors.constData(), static_cast<UINT32>(descriptors.size()),
        &data, &length);
    if (result != 0 || data == nullptr)
        return {};
    QByteArray encoded(reinterpret_cast<const char *>(data), static_cast<int>(length));
    free(data);
    return encoded;
}

void RdpWorker::sendLocalClipboardFormats()
{
    auto *clip = m_cliprdr.load();
    if (clip == nullptr || !clipboardpolicy::allowLocalToRemote())
        return;

    // 必须发 ClientCapabilities：Windows Server 2008 的 cliprdr 在收到能力
    // 声明之前不会把客户端当成剪贴板 owner，之后即使收到 format list 也不会
    // 主动来要数据（远端→本地仍能工作，因为那是另一个方向）。
    if (clip->ClientCapabilities != nullptr) {
        CLIPRDR_GENERAL_CAPABILITY_SET general = {};
        general.capabilitySetType = CB_CAPSTYPE_GENERAL;
        general.capabilitySetLength = CB_CAPSTYPE_GENERAL_LEN;
        general.version = CB_CAPS_VERSION_2;
        // 按服务端支持的位回：NO_FILE_PATHS（文件列表只带名字）和 HUGE_FILE 都是
        // 服务端先宣告、客户端再确认才生效的；缺了确认，服务端会退回"不支持文件剪贴板"。
        UINT32 generalFlags = CB_USE_LONG_FORMAT_NAMES | CB_STREAM_FILECLIP_ENABLED;
        if (m_serverFileClipNoFilePaths)
            generalFlags |= CB_FILECLIP_NO_FILE_PATHS;
        if (m_serverHugeFile)
            generalFlags |= CB_HUGE_FILE_SUPPORT_ENABLED;
        general.generalFlags = generalFlags;
        CLIPRDR_CAPABILITIES capabilities = {};
        capabilities.common.msgType = CB_CLIP_CAPS;
        capabilities.cCapabilitiesSets = 1;
        capabilities.capabilitySets = reinterpret_cast<CLIPRDR_CAPABILITY_SET *>(&general);
        const UINT capResult = clip->ClientCapabilities(clip, &capabilities);
        qInfo() << "[rdpworker] cliprdr 发送能力声明: result" << capResult;
    }

    // 文件剪贴板初始化序列：能力声明 → **临时目录** → 格式列表。临时目录告诉服务端
    // 我们这边可用的落地目录；缺了这一步，部分服务端（Windows 的 cliprdr 就是）会认为
    // 客户端不支持文件剪贴板，远端复制文件时只通告几个 shell 格式，永远不发
    // FileGroupDescriptorW——表现就是"远端复制了文件，本地剪贴板什么都没有"，
    // 而图片/文本正常。mstsc 在初始化时就发这一步，所以要跟它一致。
    if (!m_sentTempDirectory && clip->TempDirectory != nullptr) {
        CLIPRDR_TEMP_DIRECTORY tempDirectory = {};
        tempDirectory.common.msgType = CB_TEMP_DIRECTORY;
        const QByteArray tempDirUtf8 = QDir::tempPath().toUtf8();
        qstrncpy(tempDirectory.szTempDir, tempDirUtf8.constData(), sizeof(tempDirectory.szTempDir));
        const UINT tempResult = clip->TempDirectory(clip, &tempDirectory);
        m_sentTempDirectory = (tempResult == CHANNEL_RC_OK);
        qInfo() << "[rdpworker] cliprdr 发送客户端临时目录:" << QString::fromUtf8(tempDirUtf8)
                << "result" << tempResult;
    }

    // 文本和图片可以同时存在；按内容发布。Windows Server 2008 这类老服务端
    // 在只看到 CF_UNICODETEXT 时可能 ACK 了格式列表却始终不来请求；多给一个
    // CF_TEXT 让它至少有一条能走通的路（中文按 GBK 转，纯 ASCII 不受影响）。
    const QString text = localClipboardText();
    const QImage image = localClipboardImage();
    const QList<LocalFile> files = localClipboardFiles();
    QVector<CLIPRDR_FORMAT> formats;
    if (!text.isEmpty()) {
        CLIPRDR_FORMAT unicode = {};
        unicode.formatId = CF_UNICODETEXT;
        unicode.formatName = const_cast<char *>("CF_UNICODETEXT");
        formats.append(unicode);
        CLIPRDR_FORMAT ansi = {};
        ansi.formatId = CF_TEXT;
        ansi.formatName = const_cast<char *>("CF_TEXT");
        formats.append(ansi);
    }
    if (!image.isNull()) {
        CLIPRDR_FORMAT dib = {};
        dib.formatId = CF_DIB;
        dib.formatName = const_cast<char *>("CF_DIB");
        formats.append(dib);
    }
    if (!files.isEmpty()) {
        CLIPRDR_FORMAT fileList = {};
        fileList.formatId = kFileGroupDescriptorFormatId;
        fileList.formatName = const_cast<char *>(kFileGroupDescriptorName);
        formats.append(fileList);
    }
    if (formats.isEmpty())
        return;
    CLIPRDR_FORMAT_LIST list = {};
    list.common.msgType = CB_FORMAT_LIST;
    list.numFormats = static_cast<UINT32>(formats.size());
    list.formats = formats.data();
    if (clip->ClientFormatList != nullptr) {
        const UINT listResult = clip->ClientFormatList(clip, &list);
        qInfo() << "[rdpworker] cliprdr 发布本机格式: result" << listResult << "formats" << list.numFormats;
    }
}

void RdpWorker::flushClipboardFormats()
{
    if (!m_clipboardDirty.exchange(false))
        return;
    sendLocalClipboardFormats();
}

bool RdpWorker::readLocalFileChunk(int index, qint64 offset, quint32 bytes, QByteArray *data,
                                   qint64 *size) const
{
    const QList<LocalFile> files = localClipboardFiles();
    if (index < 0 || index >= files.size() || data == nullptr)
        return false;
    QFile file(files.at(index).path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const qint64 fileSize = file.size();
    if (size != nullptr)
        *size = fileSize;
    if (bytes == 0) {
        data->clear();
        return true;
    }
    if (offset < 0 || offset >= fileSize)
        return false;
    if (!file.seek(offset))
        return false;
    const qint64 remaining = fileSize - offset;
    const qint64 wanted = qMin<qint64>(bytes, remaining);
    *data = file.read(wanted);
    return data->size() == wanted;
}

void RdpWorker::sendFileContentsFailure(const CLIPRDR_FILE_CONTENTS_REQUEST *request)
{
    auto *clip = m_cliprdr.load();
    if (clip == nullptr || request == nullptr || clip->ClientFileContentsResponse == nullptr)
        return;
    CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
    response.common.msgType = CB_FILECONTENTS_RESPONSE;
    response.common.msgFlags = CB_RESPONSE_FAIL;
    response.streamId = request->streamId;
    response.cbRequested = 0;
    response.requestedData = nullptr;
    clip->ClientFileContentsResponse(clip, &response);
}

UINT RdpWorker::handleClipboardServerFileContentsRequest(CliprdrClientContext *context,
                                                          const CLIPRDR_FILE_CONTENTS_REQUEST *request)
{
    if (context == nullptr || request == nullptr || context->ClientFileContentsResponse == nullptr)
        return CHANNEL_RC_OK;
    auto *worker = static_cast<RdpWorker *>(context->custom);
    if (worker == nullptr)
        return CHANNEL_RC_OK;

    const bool sizeRequest = (request->dwFlags & FILECONTENTS_SIZE) != 0;
    const bool rangeRequest = (request->dwFlags & FILECONTENTS_RANGE) != 0;
    if (sizeRequest == rangeRequest) { // 两者必须且只能有一个
        worker->sendFileContentsFailure(request);
        return CHANNEL_RC_OK;
    }

    const quint64 offset = (quint64(request->nPositionHigh) << 32) | request->nPositionLow;
    QByteArray data;
    qint64 size = 0;
    bool ok = false;
    if (sizeRequest) {
        // FILECONTENTS_SIZE: 返回 8 字节文件长度（不读文件内容）。
        const QList<LocalFile> files = worker->localClipboardFiles();
        if (request->listIndex < files.size()) {
            size = files.at(request->listIndex).size;
            data.resize(8);
            for (int i = 0; i < 8; ++i)
                data[i] = char((quint64(size) >> (i * 8)) & 0xff);
            ok = true;
        }
    } else {
        ok = worker->readLocalFileChunk(static_cast<int>(request->listIndex), static_cast<qint64>(offset),
                                        request->cbRequested, &data, &size);
    }

    CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
    response.common.msgType = CB_FILECONTENTS_RESPONSE;
    response.streamId = request->streamId;
    if (!ok) {
        response.common.msgFlags = CB_RESPONSE_FAIL;
    } else {
        response.common.msgFlags = CB_RESPONSE_OK;
        response.cbRequested = static_cast<UINT32>(data.size());
        response.requestedData = reinterpret_cast<const BYTE *>(data.constData());
    }
    return context->ClientFileContentsResponse(context, &response);
}

bool RdpWorker::prepareRemoteFiles(const QByteArray &data)
{
    FILEDESCRIPTORW *descriptors = nullptr;
    UINT32 count = 0;
    const UINT parseResult = cliprdr_parse_file_list(
        reinterpret_cast<const BYTE *>(data.constData()), static_cast<UINT32>(data.size()), &descriptors,
        &count);
    if (parseResult != 0 || descriptors == nullptr || count == 0) {
        free(descriptors);
        return false;
    }

    if (!m_clipboardTempPath.isEmpty())
        QDir(m_clipboardTempPath).removeRecursively();
    m_clipboardTempPath = QDir::tempPath() + QStringLiteral("/tatoterm-rdp-clip-")
                          + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!QDir().mkpath(m_clipboardTempPath)) {
        free(descriptors);
        m_clipboardTempPath.clear();
        return false;
    }

    m_remoteFiles.clear();
    m_fileStreams.clear();
    m_nextFileStreamId = 1;
    m_remoteFileIndex = -1;
    for (UINT32 i = 0; i < count; ++i) {
        const FILEDESCRIPTORW &d = descriptors[i];
        if ((d.dwFileAttributes & 0x10) != 0) // FILE_ATTRIBUTE_DIRECTORY
            continue;
        QString name;
        for (int j = 0; j < 260 && d.cFileName[j] != 0; ++j)
            name.append(QChar(d.cFileName[j]));
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (name.startsWith(QLatin1Char('/')) || name.contains(QStringLiteral(".."))
            || name == QStringLiteral("."))
            continue;
        const QString relative = name;
        const QString path = m_clipboardTempPath + QLatin1Char('/') + relative;
        if ((d.dwFileAttributes & 0x10) != 0) { // FILE_ATTRIBUTE_DIRECTORY
            QDir().mkpath(path);
            continue;
        }
        if (relative.isEmpty())
            continue;
        QDir().mkpath(QFileInfo(path).absolutePath());
        RemoteFile file;
        file.name = relative;
        file.path = path;
        file.size = (qint64(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
        m_remoteFiles.append(file);
    }
    free(descriptors);
    if (m_remoteFiles.isEmpty())
        return false;
    startNextRemoteFile();
    return true;
}

void RdpWorker::sendFileContentsRequest(int index, bool sizeRequest, qint64 offset, quint32 bytes)
{
    auto *clip = m_cliprdr.load();
    if (clip == nullptr || clip->ClientFileContentsRequest == nullptr
        || index < 0 || index >= m_remoteFiles.size())
        return;
    const quint32 stream = m_nextFileStreamId++;
    m_fileStreams.insert(stream, qMakePair(index, sizeRequest));
    CLIPRDR_FILE_CONTENTS_REQUEST request = {};
    request.common.msgType = CB_FILECONTENTS_REQUEST;
    request.streamId = stream;
    request.listIndex = static_cast<UINT32>(index);
    request.dwFlags = sizeRequest ? FILECONTENTS_SIZE : FILECONTENTS_RANGE;
    request.cbRequested = sizeRequest ? 8 : bytes;
    if (!sizeRequest) {
        request.nPositionLow = static_cast<UINT32>(offset & 0xffffffff);
        request.nPositionHigh = static_cast<UINT32>((quint64(offset) >> 32) & 0xffffffff);
    }
    clip->ClientFileContentsRequest(clip, &request);
}

void RdpWorker::startNextRemoteFile()
{
    ++m_remoteFileIndex;
    if (m_remoteFileIndex >= m_remoteFiles.size()) {
        finishRemoteFileDownload();
        return;
    }
    // 先要真实文件长度；远端可能把 descriptor 的长度写成 0/旧值。
    sendFileContentsRequest(m_remoteFileIndex, true, 0, 8);
}

void RdpWorker::finishRemoteFileDownload()
{
    QStringList paths;
    for (const RemoteFile &file : m_remoteFiles) {
        if (QFileInfo::exists(file.path))
            paths.append(file.path);
    }
    m_remoteFileIndex = m_remoteFiles.size();
    m_fileStreams.clear();
    if (!paths.isEmpty())
        emit clipboardFilesReceived(paths);
    qInfo() << "[rdpworker] cliprdr 远端文件下载完成:" << paths.size();
}

UINT RdpWorker::handleClipboardServerFileContentsResponse(CliprdrClientContext *context,
                                                           const CLIPRDR_FILE_CONTENTS_RESPONSE *response)
{
    if (context == nullptr || response == nullptr)
        return CHANNEL_RC_OK;
    auto *worker = static_cast<RdpWorker *>(context->custom);
    if (worker == nullptr)
        return CHANNEL_RC_OK;
    auto it = worker->m_fileStreams.find(response->streamId);
    if (it == worker->m_fileStreams.end())
        return CHANNEL_RC_OK;
    const int index = it->first;
    const bool sizeRequest = it->second;
    worker->m_fileStreams.erase(it);

    if (index < 0 || index >= worker->m_remoteFiles.size()
        || (response->common.msgFlags & CB_RESPONSE_FAIL)) {
        qWarning() << "[rdpworker] cliprdr 远端文件内容请求失败:" << response->streamId;
        worker->m_remoteFiles.clear();
        worker->m_fileStreams.clear();
        return CHANNEL_RC_OK;
    }

    auto &file = worker->m_remoteFiles[index];
    if (sizeRequest) {
        if (response->requestedData == nullptr || response->cbRequested < 8) {
            file.size = 0;
        } else {
            quint64 size = 0;
            for (int i = 0; i < 8; ++i)
                size |= quint64(response->requestedData[i]) << (i * 8);
            file.size = static_cast<qint64>(size);
        }
        QFile out(file.path);
        if (!out.open(QIODevice::WriteOnly)) {
            worker->m_remoteFiles.clear();
            return CHANNEL_RC_OK;
        }
        out.close();
        if (file.size == 0) {
            worker->startNextRemoteFile();
        } else {
            worker->sendFileContentsRequest(index, false, 0, 1024 * 1024);
        }
        return CHANNEL_RC_OK;
    }

    if (response->requestedData == nullptr || response->cbRequested == 0) {
        qWarning() << "[rdpworker] cliprdr 远端文件内容为空:" << file.name;
        worker->m_remoteFiles.clear();
        return CHANNEL_RC_OK;
    }
    QFile out(file.path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Append)) {
        worker->m_remoteFiles.clear();
        return CHANNEL_RC_OK;
    }
    out.write(reinterpret_cast<const char *>(response->requestedData), response->cbRequested);
    out.close();
    file.received += response->cbRequested;
    if (file.received >= file.size) {
        worker->startNextRemoteFile();
    } else {
        worker->sendFileContentsRequest(index, false, file.received,
                                        static_cast<quint32>(qMin<qint64>(1024 * 1024, file.size - file.received)));
    }
    return CHANNEL_RC_OK;
}

UINT RdpWorker::handleClipboardMonitorReady(CliprdrClientContext *context,
                                             const CLIPRDR_MONITOR_READY * /*monitorReady*/)
{
    auto *worker = static_cast<RdpWorker *>(context != nullptr ? context->custom : nullptr);
    if (worker != nullptr)
        worker->sendLocalClipboardFormats();
    return CHANNEL_RC_OK;
}

UINT RdpWorker::handleClipboardServerCapabilities(CliprdrClientContext *context,
                                                   const CLIPRDR_CAPABILITIES *capabilities)
{
    if (context == nullptr || capabilities == nullptr)
        return CHANNEL_RC_OK;
    auto *worker = static_cast<RdpWorker *>(context->custom);
    // 服务端能力声明里的 CB_STREAM_FILECLIP_ENABLED 决定它能不能流式传文件内容。
    // 服务端没宣告这个位时，后面发 CB_FILECONTENTS_REQUEST 会被 FreeRDP 的通道
    // 直接丢掉（"feature not announced"），远端文件就永远下载不下来。
    if (capabilities->capabilitySets != nullptr && capabilities->cCapabilitiesSets > 0) {
        const auto *general =
            reinterpret_cast<const CLIPRDR_GENERAL_CAPABILITY_SET *>(capabilities->capabilitySets);
        if (general->capabilitySetType == CB_CAPSTYPE_GENERAL) {
            const UINT32 flags = general->generalFlags;
            if (worker != nullptr) {
                worker->m_serverFileClip = (flags & CB_STREAM_FILECLIP_ENABLED) != 0;
                worker->m_serverFileClipNoFilePaths = (flags & CB_FILECLIP_NO_FILE_PATHS) != 0;
                worker->m_serverHugeFile = (flags & CB_HUGE_FILE_SUPPORT_ENABLED) != 0;
            }
            qInfo() << "[rdpworker] cliprdr 服务端能力: version" << general->version << "flags"
                    << flags << "longNames" << ((flags & CB_USE_LONG_FORMAT_NAMES) != 0)
                    << "fileClip" << ((flags & CB_STREAM_FILECLIP_ENABLED) != 0)
                    << "noFilePaths" << ((flags & CB_FILECLIP_NO_FILE_PATHS) != 0);
        }
    }
    return CHANNEL_RC_OK;
}

UINT RdpWorker::handleClipboardServerFormatListResponse(CliprdrClientContext *context,
                                                         const CLIPRDR_FORMAT_LIST_RESPONSE *response)
{
    Q_UNUSED(context);
    qInfo() << "[rdpworker] cliprdr 对端已响应本机格式列表: flags" << response->common.msgFlags;
    return CHANNEL_RC_OK;
}

UINT RdpWorker::handleClipboardServerFormatList(CliprdrClientContext *context,
                                                 const CLIPRDR_FORMAT_LIST *formatList)
{
    if (context == nullptr || formatList == nullptr)
        return CHANNEL_RC_OK;
    qInfo() << "[rdpworker] cliprdr 收到远端格式列表:" << formatList->numFormats;
    for (UINT32 i = 0; i < formatList->numFormats; ++i) {
        const CLIPRDR_FORMAT &f = formatList->formats[i];
        qInfo() << "[rdpworker] cliprdr 远端格式" << i << "id" << f.formatId
                << "name" << (f.formatName != nullptr ? f.formatName : "(null)");
    }
    // 收到对端的格式列表必须先 ACK；Windows Server 2008 会等这个响应，
    // 不回的话后面的格式/数据请求可能被它忽略。
    if (context->ClientFormatListResponse != nullptr) {
        CLIPRDR_FORMAT_LIST_RESPONSE ack = {};
        ack.common.msgType = CB_FORMAT_LIST_RESPONSE;
        ack.common.msgFlags = CB_RESPONSE_OK;
        context->ClientFormatListResponse(context, &ack);
    }
    if (!clipboardpolicy::allowRemoteToLocal())
        return CHANNEL_RC_OK;
    // 优先级：文件列表 > 图片 > Unicode 文本。Windows 复制文件时通常同时
    // 带 FileGroupDescriptorW 和 text/uri-list，选文件才是用户期望的。
    auto requestFormat = [&](UINT32 formatId, RequestedClipboardKind kind) -> UINT {
        CLIPRDR_FORMAT_DATA_REQUEST request = {};
        request.common.msgType = CB_FORMAT_DATA_REQUEST;
        request.requestedFormatId = formatId;
        auto *worker = static_cast<RdpWorker *>(context->custom);
        if (worker != nullptr) {
            worker->m_requestedClipboardFormat = formatId;
            worker->m_requestedClipboardKind = kind;
        }
        if (context->ClientFormatDataRequest != nullptr)
            return context->ClientFormatDataRequest(context, &request);
        return CHANNEL_RC_OK;
    };
    // 文件列表格式按**名字**认：formatId 是服务端动态分配的，协议里明确说不能写死
    // 0xC000。Unicode 版是 FileGroupDescriptorW，ANSI 版是 FileGroupDescriptor。
    for (UINT32 i = 0; i < formatList->numFormats; ++i) {
        const char *name = formatList->formats[i].formatName;
        const bool fgd = name != nullptr
            && (strcmp(name, kFileGroupDescriptorName) == 0
                || strcmp(name, kFileGroupDescriptorAnsiName) == 0);
        if (fgd) {
            qInfo() << "[rdpworker] cliprdr 选择远端文件格式 id" << formatList->formats[i].formatId
                    << "name" << name;
            return requestFormat(formatList->formats[i].formatId, RequestedClipboardKind::FileList);
        }
    }
    // 少数实现直接用 CF_HDROP(0x000F) 通告文件列表；请求回来的数据同样按文件列表解析
    // （能解析就说明它给的是 FGD 结构；解析失败会打日志，方便判断对方到底给了什么）。
    for (UINT32 i = 0; i < formatList->numFormats; ++i) {
        if (formatList->formats[i].formatId == CF_HDROP) {
            qInfo() << "[rdpworker] cliprdr 远端用 CF_HDROP 通告文件列表，尝试请求";
            return requestFormat(CF_HDROP, RequestedClipboardKind::FileList);
        }
    }
    for (UINT32 i = 0; i < formatList->numFormats; ++i) {
        const UINT32 id = formatList->formats[i].formatId;
        if (id == CF_DIB || id == CF_DIBV5) {
            qInfo() << "[rdpworker] cliprdr 选择远端图片格式 id" << id;
            return requestFormat(id, RequestedClipboardKind::Image);
        }
    }
    for (UINT32 i = 0; i < formatList->numFormats; ++i) {
        if (formatList->formats[i].formatId == CF_UNICODETEXT) {
            qInfo() << "[rdpworker] cliprdr 选择远端文本格式";
            return requestFormat(CF_UNICODETEXT, RequestedClipboardKind::Text);
        }
    }
    return CHANNEL_RC_OK;
}

UINT RdpWorker::handleClipboardServerFormatDataRequest(CliprdrClientContext *context,
                                                        const CLIPRDR_FORMAT_DATA_REQUEST *request)
{
    if (context == nullptr || request == nullptr || context->ClientFormatDataResponse == nullptr)
        return CHANNEL_RC_OK;
    auto *worker = static_cast<RdpWorker *>(context->custom);
    CLIPRDR_FORMAT_DATA_RESPONSE response = {};
    response.common.msgType = CB_FORMAT_DATA_RESPONSE;
    const bool allowed = clipboardpolicy::allowLocalToRemote();
    const QString text = allowed && worker != nullptr ? worker->localClipboardText() : QString();
    qInfo() << "[rdpworker] cliprdr 远端请求本机文本: format" << request->requestedFormatId
            << "chars" << text.size();
    QByteArray encoded;
    const bool unicode = request->requestedFormatId == CF_UNICODETEXT;
    const bool ansi = request->requestedFormatId == CF_TEXT;
    const bool dib = request->requestedFormatId == CF_DIB || request->requestedFormatId == CF_DIBV5;
    const bool fileList = request->requestedFormatId == kFileGroupDescriptorFormatId;
    if (fileList && worker != nullptr) {
        encoded = worker->encodeLocalFileList();
    } else if (dib && worker != nullptr) {
        encoded = rdpclipboard::encodeDib(worker->localClipboardImage());
    } else if (!text.isEmpty() && (unicode || ansi)) {
        encoded = unicode ? rdpclipboard::encodeUnicodeText(text) : rdpclipboard::encodeAnsiText(text);
    }
    if (!encoded.isEmpty()) {
        response.common.msgFlags = CB_RESPONSE_OK;
        response.common.dataLen = static_cast<UINT32>(encoded.size());
        response.requestedFormatData = reinterpret_cast<const BYTE *>(encoded.constData());
    } else {
        response.common.msgFlags = CB_RESPONSE_FAIL;
        response.common.dataLen = 0;
        response.requestedFormatData = nullptr;
    }
    return context->ClientFormatDataResponse(context, &response);
}

UINT RdpWorker::handleClipboardServerFormatDataResponse(CliprdrClientContext *context,
                                                         const CLIPRDR_FORMAT_DATA_RESPONSE *response)
{
    if (context == nullptr || response == nullptr)
        return CHANNEL_RC_OK;
    auto *worker = static_cast<RdpWorker *>(context->custom);
    if (response->common.msgFlags & CB_RESPONSE_FAIL) {
        qWarning() << "[rdpworker] cliprdr 远端格式数据请求失败: kind"
                   << (worker != nullptr ? static_cast<int>(worker->m_requestedClipboardKind) : -1)
                   << "format" << (worker != nullptr ? worker->m_requestedClipboardFormat : 0)
                   << "flags" << response->common.msgFlags;
        return CHANNEL_RC_OK;
    }
    if (!clipboardpolicy::allowRemoteToLocal())
        return CHANNEL_RC_OK;
    if (worker == nullptr || response->requestedFormatData == nullptr || response->common.dataLen == 0) {
        qWarning() << "[rdpworker] cliprdr 远端格式数据为空: kind"
                   << (worker != nullptr ? static_cast<int>(worker->m_requestedClipboardKind) : -1)
                   << "format" << (worker != nullptr ? worker->m_requestedClipboardFormat : 0)
                   << "dataLen" << (response != nullptr ? response->common.dataLen : 0);
        return CHANNEL_RC_OK;
    }
    const QByteArray data(reinterpret_cast<const char *>(response->requestedFormatData),
                          static_cast<int>(response->common.dataLen));
    if (worker->m_requestedClipboardKind == RequestedClipboardKind::FileList) {
        qInfo() << "[rdpworker] cliprdr 收到远端文件列表数据: bytes" << data.size() << "format"
                << worker->m_requestedClipboardFormat;
        if (!worker->prepareRemoteFiles(data)) {
            qWarning() << "[rdpworker] cliprdr 远端文件列表解析失败: bytes" << data.size()
                       << "head" << data.left(16).toHex();
        }
        return CHANNEL_RC_OK;
    }
    if (worker->m_requestedClipboardFormat == CF_DIB
        || worker->m_requestedClipboardFormat == CF_DIBV5) {
        const QImage image = rdpclipboard::decodeDib(data);
        if (!image.isNull())
            emit worker->clipboardImageReceived(image);
        return CHANNEL_RC_OK;
    }
    const QString text = rdpclipboard::decodeUnicodeText(data);
    if (!text.isEmpty())
        emit worker->clipboardTextReceived(text);
    return CHANNEL_RC_OK;
}

// 代理（SOCKS5 / HTTP CONNECT）——**每条连接单独配**，跟上面那些从设置页读
// 全局默认的项不同，参数由 RdpConnectParams 一路传进来（见 core/proxyconfig.h）。
//
// 用的是 FreeRDP 自带的传输层代理支持，不是"本机开个中继端口"。两点好处：
//   1. 没有证书主机名对不上的问题——TLS 用的还是真实 ServerHostname，代理只
//      在更底下的 socket 层把连接接过去；
//   2. 不用自己维护中继线程/端口生命周期。
// 实测（Debian 13 / FreeRDP 3.31.1）：HTTP 档会向代理发
// `CONNECT host:port HTTP/1.1`，SOCKS 档发 SOCKS5 问候（`05 01 00`），两种都
// 真的生效；ProxyUsername/ProxyPassword 也认。
//
// **必须在 freerdp_connect() 之前调**：这几个值决定传输层怎么建连接。
void RdpWorker::applyProxySettings(rdpSettings *settings)
{
    if (!m_params.proxy.isEnabled())
        return;

    const UINT32 proxyType = m_params.proxy.type == ProxyType::Http ? PROXY_TYPE_HTTP : PROXY_TYPE_SOCKS;
    freerdp_settings_set_uint32(settings, FreeRDP_ProxyType, proxyType);
    freerdp_settings_set_string(settings, FreeRDP_ProxyHostname, m_params.proxy.host.toUtf8().constData());
    freerdp_settings_set_uint16(settings, FreeRDP_ProxyPort, m_params.proxy.port);
    if (!m_params.proxy.username.isEmpty()) {
        freerdp_settings_set_string(settings, FreeRDP_ProxyUsername,
                                     m_params.proxy.username.toUtf8().constData());
        freerdp_settings_set_string(settings, FreeRDP_ProxyPassword,
                                     m_params.proxyPassword.toUtf8().constData());
    }
    qInfo() << "[rdpworker] 经代理连接:" << m_params.proxy.describe() << "->" << m_params.host
            << m_params.port;
}

// 设置页"远程桌面 · RDP · 安全层"。对应 xfreerdp 的 /sec:。
//
// **默认是自动协商**：三种全开，库按 NLA → TLS → RDP 的顺序跟服务端谈。绝大
// 多数情况下不该动它。强制指定只有两个实际用途：老服务器不支持 NLA（Windows
// Server 2003/XP 那个年代，或者关掉了 NLA 的机器），以及排查"到底卡在哪一层"。
//
// 强制某一档就是"只开它、关掉其余"，跟 xfreerdp 的 /sec:nla 语义一致。
void RdpWorker::applySecuritySettings(rdpSettings *settings, bool legacyTls)
{
    const QString mode =
        QSettings().value(QStringLiteral("remoteDesktop/rdpSecurity"), QStringLiteral("auto")).toString();
    const bool automatic = mode == QStringLiteral("auto");
    freerdp_settings_set_bool(settings, FreeRDP_NlaSecurity, automatic || mode == QStringLiteral("nla"));
    freerdp_settings_set_bool(settings, FreeRDP_TlsSecurity, automatic || mode == QStringLiteral("tls"));
    freerdp_settings_set_bool(settings, FreeRDP_RdpSecurity, automatic || mode == QStringLiteral("rdp"));
    // ExtSecurity(CredSSP 扩展)不在自动档里主动开——xfreerdp 默认也不开，
    // 只有 /sec:ext 才开。这里暂时不给这一档，需要时再加。
    freerdp_settings_set_bool(settings, FreeRDP_ExtSecurity, FALSE);
    // 走传统 RDP 安全层时必须显式声明，否则库仍然按 TLS 那套准备。
    freerdp_settings_set_bool(settings, FreeRDP_UseRdpSecurityLayer, mode == QStringLiteral("rdp"));

    // TLS 兼容性只作为**失败后的第二次尝试**：Windows 主机自签的 RDP 证书
    // 常常还是 SHA-1 签名的，OpenSSL 3 默认安全等级会拒掉；首次失败后
    // run() 会重建 context，用 legacyTls=true 再连一次。首次连接保持
    // FreeRDP 默认（SECLEVEL_112BIT），不能一上来就全局降级。
    //
    // 兼容模式下证书可不可信仍由上面的证书确认(TOFU + 变更强提示)把关，
    // 不依赖 OpenSSL 的链校验。
    if (legacyTls) {
        freerdp_settings_set_uint32(settings, FreeRDP_TlsSecLevel, 0);
        freerdp_settings_set_string(settings, FreeRDP_AllowedTlsCiphers, "ALL:@SECLEVEL=0");
    }
}

BOOL RdpWorker::handlePreConnect(freerdp *instance)
{
    // **必须先注册静态 addin provider**。不注册的话
    // freerdp_load_channel_addin_entry() 只会去磁盘上找 libfreerdp-*-client.so
    // 这种动态插件；Debian(以及不少发行版)把通道 addin 静态编进了
    // libfreerdp-client3，磁盘上根本没有那些 .so，于是 rdpsnd/rdpdr 一律加载
    // 失败。FreeRDP 自带的客户端程序都在启动时注册过这一行，我们手工建
    // context 就得自己补上。
    //
    // 实测证据：freerdp_channels_load_static_addin_entry("rdpdr", …) 明明能
    // 返回入口地址，而 freerdp_client_load_addins() 照样报 "Failed to load
    // channel rdpdr"——差别就在这个 provider 上。
    freerdp_register_addin_provider(freerdp_channels_load_static_addin_entry, 0);

    // 把配好的那些通道真正加载起来。不调这个的话 rdpsnd/drive 只是留在
    // settings 里的一串名字，通道永远不会被创建。
    //
    // **失败绝不能让整条连接失败**。第一版这里 return FALSE，结果是：在没有
    // 对应 addin 的机器上，用户一打开"音频重定向"，RDP 就完全连不上，而且
    // 报的是 "A configuration error prevented a connection"，根本看不出跟那个
    // 勾选框有关。少一个可选通道就降级掉那个功能，不要连累主功能。
    if (!freerdp_client_load_addins(instance->context->channels, instance->context->settings))
        qWarning() << "[rdpworker] 部分通道加载失败，相关功能(音频/驱动器重定向/剪贴板)不会生效，连接继续";

    // cliprdr 的接口要等通道 Connected 事件才有（PreConnect 时 channel 还没
    // open，get_static_channel_interface 一定是空）。这里先试一次，主要是
    // 为了把回调尽早挂上；真正的兜底在 handleChannelConnected()。
    if (auto *clip = static_cast<CliprdrClientContext *>(
            freerdp_channels_get_static_channel_interface(instance->context->channels, "cliprdr"))) {
        if (RdpWorker *worker = workerFromContext(instance->context))
            worker->configureClipboard(clip);
    }
    return TRUE;
}

BOOL RdpWorker::handlePostConnect(freerdp *instance)
{
    // 软件 GDI 渲染路径的初始化必须放在 PostConnect(而不是 PreConnect)——
    // 这时候能力协商已经完成，desktop 尺寸等信息才是最终确定的值。
    // PIXEL_FORMAT_BGRX32 特意选的：FreeRDP 的像素格式命名是按"内存里的
    // 字节顺序"来的(color.h 顶部文档注释明确写了"format naming scheme is
    // based on byte position in memory"，不是 Qt/Cairo 那种"32 位整数值
    // 0xAARRGGBB"的命名习惯)——BGRX32 = 内存字节序 B,G,R,X，这才是跟
    // QImage::Format_RGB32 的小端内存布局字节对齐的那个，不是看起来更像的
    // XRGB32(那个反而对不上，会导致红蓝通道对调)。
    if (!gdi_init(instance, PIXEL_FORMAT_BGRX32))
        return FALSE;
    instance->context->update->EndPaint = &RdpWorker::handleEndPaint;
    // **DesktopResize 必须设**。GFX 图形管线一上来就会走 gdi_ResetGraphics，
    // 那里直接调 update->DesktopResize，**不做空指针保护**——不设的话通道一
    // 连上就段错误（栈里是 rdpgfx → libfreerdp3 gdi_resize 附近调用空函数
    // 指针）。不开 GFX 时这条路根本不走，所以以前一直没暴露。
    instance->context->update->DesktopResize = &RdpWorker::handleDesktopResize;
    return TRUE;
}

BOOL RdpWorker::handleDesktopResize(rdpContext *context)
{
    if (context == nullptr || context->gdi == nullptr)
        return FALSE;
    const UINT32 width = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopWidth);
    const UINT32 height = freerdp_settings_get_uint32(context->settings, FreeRDP_DesktopHeight);
    if (!gdi_resize(context->gdi, width, height))
        return FALSE;
    if (RdpWorker *worker = workerFromContext(context))
        worker->emitCurrentFrame(context->gdi);
    return TRUE;
}

BOOL RdpWorker::handleEndPaint(rdpContext *context)
{
    if (RdpWorker *worker = workerFromContext(context))
        worker->emitCurrentFrame(context->gdi);
    return TRUE;
}

void RdpWorker::emitCurrentFrame(rdpGdi *gdi)
{
    if (gdi == nullptr || gdi->primary_buffer == nullptr)
        return;
    QImage frame(gdi->primary_buffer, gdi->width, gdi->height, static_cast<int>(gdi->stride),
                 QImage::Format_RGB32);
    emit frameChanged(frame.copy());
}

DWORD RdpWorker::handleVerifyCertificateEx(freerdp *instance, const char *host, UINT16 port,
                                            const char *commonName, const char *subject, const char *issuer,
                                            const char *fingerprint, DWORD flags)
{
    Q_UNUSED(subject);
    Q_UNUSED(issuer);
    Q_UNUSED(flags);
    // Phase 5：交互规格"主机指纹变化"一条——真正接进 TrustStore 的 TOFU
    // 流程了，见 confirmCertificate()。这个回调本身跟 flags 里的
    // VERIFY_CERT_FLAG_CHANGED/_MISMATCH 无关，判断"是不是变了"完全交给
    // GUI 线程那边查 TrustStore 来决定，这里只负责把原始信息转发过去。
    RdpWorker *worker = workerFromContext(instance->context);
    if (worker == nullptr)
        return 2; // 拿不到 worker 实例这种不该发生的情况，退回"仅本次接受"，不平白阻断连接
    return worker->confirmCertificate(QString::fromUtf8(host), port, QString::fromUtf8(commonName),
                                       QString::fromUtf8(fingerprint));
}

DWORD RdpWorker::confirmCertificate(const QString &host, quint16 port, const QString &commonName,
                                     const QString &fingerprint)
{
    // 默认值 true 只是防御性的兜底(理论上不会被用到)——如果因为某种原因
    // 这个信号没有连到任何 BlockingQueuedConnection 槽(接线断了)，
    // outAccepted 就不会被写，保持这个初值，让连接"仅本次接受"而不是
    // 平白把所有 RDP 连接都拒掉；真正搭好的接线里，emit 这一行会一直
    // 阻塞到 RdpSession::handleCertificateVerification() 在 GUI 线程跑完、
    // 写好最终结果才返回。
    bool accepted = true;
    emit certificateVerificationRequested(host, port, commonName, fingerprint, &accepted);
    // 返回值约定见 freerdp.h 里 pVerifyCertificateEx 的文档注释：
    // 1=接受并持久化、2=仅本次会话接受、其它=拒绝。持久化信任(TOFU 记录/
    // 更新)已经在 GUI 线程那边通过 TrustStore::trustFingerprint() 做过了，
    // 这里统一用 2 就够，不需要再让 FreeRDP 自己额外做一次证书持久化。
    return accepted ? 2 : 0;
}

BOOL RdpWorker::handlePointerNew(rdpContext *context, rdpPointer *pointer)
{
    auto *inst = reinterpret_cast<RdpPointerInstance *>(pointer);
    inst->image = new QImage(static_cast<int>(pointer->width), static_cast<int>(pointer->height),
                              QImage::Format_ARGB32);
    inst->image->fill(Qt::transparent);
    // PIXEL_FORMAT_BGRA32 而不是看起来更像的 ARGB32——FreeRDP 的像素格式
    // 命名是按内存字节序来的，见 handlePostConnect() 里 PIXEL_FORMAT_BGRX32
    // 那条注释，这里是同一个坑，同一个结论：BGRA32 才是跟
    // QImage::Format_ARGB32 的小端内存布局字节对齐的那个。palette 只有
    // xorBpp==8(索引色)的指针会用到，其它位深传了也不会被读。
    const gdiPalette *palette = context->gdi != nullptr ? &context->gdi->palette : nullptr;
    if (!freerdp_image_copy_from_pointer_data(
            inst->image->bits(), PIXEL_FORMAT_BGRA32, static_cast<UINT32>(inst->image->bytesPerLine()), 0, 0,
            pointer->width, pointer->height, pointer->xorMaskData, pointer->lengthXorMask, pointer->andMaskData,
            pointer->lengthAndMask, pointer->xorBpp, palette)) {
        delete inst->image;
        inst->image = nullptr;
    }
    return TRUE;
}

void RdpWorker::handlePointerFree(rdpContext *context, rdpPointer *pointer)
{
    Q_UNUSED(context);
    auto *inst = reinterpret_cast<RdpPointerInstance *>(pointer);
    delete inst->image;
    inst->image = nullptr;
}

BOOL RdpWorker::handlePointerSet(rdpContext *context, rdpPointer *pointer)
{
    auto *inst = reinterpret_cast<RdpPointerInstance *>(pointer);
    RdpWorker *worker = workerFromContext(context);
    // rdpPointer::xPos/yPos 对应的是 POINTER_COLOR_UPDATE 的
    // hotSpotX/hotSpotY(热点坐标，不是屏幕位置)——New 阶段解码时原样从
    // 协议更新里搬过来的，见 pointer.h 里 POINTER_COLOR_UPDATE 的字段命名。
    if (worker != nullptr && inst->image != nullptr)
        emit worker->cursorShapeChanged(*inst->image, static_cast<int>(pointer->xPos), static_cast<int>(pointer->yPos));
    return TRUE;
}

BOOL RdpWorker::handlePointerSetNull(rdpContext *context)
{
    if (RdpWorker *worker = workerFromContext(context))
        emit worker->cursorHidden();
    return TRUE;
}

BOOL RdpWorker::handlePointerSetDefault(rdpContext *context)
{
    // 我们没有"本地默认指针"这个概念(RemoteDisplayView 的本地系统指针
    // 一直是隐藏的，只画服务端推来的形状)，跟 SetNull 处理成一样：这一刻
    // 不画任何叠加，等下一个真正的 PointerNew+Set 到来。
    if (RdpWorker *worker = workerFromContext(context))
        emit worker->cursorHidden();
    return TRUE;
}

void RdpWorker::run()
{
    freerdp *instance = nullptr;
    rdpContext *context = nullptr;
    UINT32 connectError = 0;

    // 连接尝试封装成 lambda：首次用 FreeRDP/OpenSSL 的默认 TLS 安全等级；
    // 只有明确报 TLS 握手失败时，才销毁这个半初始化 context，用兼容等级
    // （SHA-1 证书/旧套件）重新建一个。不能在同一 context 上直接 freerdp_connect()
    // 重试，失败的 TLS 状态会残留。
    const auto connectOnce = [this, &instance, &context, &connectError](bool legacyTls) -> bool {

        // 走官方的客户端 context 建法。手工 freerdp_new()+freerdp_context_new()
        // 那条路会让公共客户端层整个失效，见上面 RdpClientContext 的注释。
        RDP_CLIENT_ENTRY_POINTS entryPoints = {};
        entryPoints.Size = sizeof(entryPoints);
        entryPoints.Version = RDP_CLIENT_INTERFACE_VERSION;
        entryPoints.ContextSize = sizeof(RdpClientContext);
        context = freerdp_client_context_new(&entryPoints);
        if (context == nullptr) {
            connectError = ERRCONNECT_CONNECT_UNDEFINED;
            return false;
        }
        instance = context->instance;

        auto *clientContext = reinterpret_cast<RdpClientContext *>(context);
        clientContext->worker = this;
        m_context.store(context);

        // 指针(鼠标光标)形状——见文件顶部 RdpPointerInstance 的注释。size 字段
        // 决定 Pointer_Alloc() 实际分配的字节数，必须填 RdpPointerInstance 的
        // 大小(不是 rdpPointer 自己的)，不然 New/Set/Free 回调里的强转会越界
        // 访问 image 那个额外字段。graphics 在 freerdp_context_new() 时就已经
        // 分配好，不需要等到 PostConnect。
        rdpPointer pointerPrototype = {};
        pointerPrototype.size = sizeof(RdpPointerInstance);
        pointerPrototype.New = &RdpWorker::handlePointerNew;
        pointerPrototype.Free = &RdpWorker::handlePointerFree;
        pointerPrototype.Set = &RdpWorker::handlePointerSet;
        pointerPrototype.SetNull = &RdpWorker::handlePointerSetNull;
        pointerPrototype.SetDefault = &RdpWorker::handlePointerSetDefault;
        graphics_register_pointer(context->graphics, &pointerPrototype);

        rdpSettings *settings = context->settings;
        const QByteArray hostUtf8 = m_params.host.toUtf8();
        freerdp_settings_set_string(settings, FreeRDP_ServerHostname, hostUtf8.constData());
        freerdp_settings_set_uint32(settings, FreeRDP_ServerPort, m_params.port);
        if (!m_params.username.isEmpty())
            freerdp_settings_set_string(settings, FreeRDP_Username, m_params.username.toUtf8().constData());
        if (!m_params.domain.isEmpty())
            freerdp_settings_set_string(settings, FreeRDP_Domain, m_params.domain.toUtf8().constData());
        if (!m_params.password.isEmpty())
            freerdp_settings_set_string(settings, FreeRDP_Password, m_params.password.toUtf8().constData());
        freerdp_settings_set_uint32(settings, FreeRDP_DesktopWidth,
                                     static_cast<UINT32>(m_params.desktopWidth > 0 ? m_params.desktopWidth : 1280));
        freerdp_settings_set_uint32(
            settings, FreeRDP_DesktopHeight, static_cast<UINT32>(m_params.desktopHeight > 0 ? m_params.desktopHeight : 800));
        // 设置页"远程桌面 · RDP · 色深"——全局默认，不是每条连接单独配(那需要
        // ConnectionProfile::protocolOptions 真的被读取，这一轮没做，见
        // docs/ARCHITECTURE.md 远程桌面页那一条的说明)。直接在这个 worker
        // 线程里现读 QSettings(新建一个局部 QSettings 实例，线程安全)，不用
        // 为了传一个 int 把 RdpConnectParams/RdpClient::ConnectParams 两层
        // struct 都加一个字段。
        const int colorDepth = QSettings().value(QStringLiteral("remoteDesktop/rdpColorDepth"), 32).toInt();
        freerdp_settings_set_uint32(settings, FreeRDP_ColorDepth,
                                     static_cast<UINT32>(colorDepth == 16 ? 16 : 32));
        freerdp_settings_set_bool(settings, FreeRDP_SoftwareGdi, TRUE);
        applySecuritySettings(settings, legacyTls);

        applyUserSettings(instance, settings);
        applyProxySettings(settings);
        m_settingsHandle.store(settings);

        // GFX/音频/剪贴板这些通道连上时要做各自的初始化。FreeRDP 自带的这对
        // 处理函数把 rdpgfx→gdi_graphics_pipeline_init() 那套全包了，自己写一遍
        // 没有意义。**必须在 freerdp_connect() 之前订阅**。
        PubSub_SubscribeChannelConnected(instance->context->pubSub,
                                          freerdp_client_OnChannelConnectedEventHandler);
        // 自己的订阅要在 FreeRDP 公共处理之前/之后都行，PubSub 会全部回调；
        // cliprdr 的 CliprdrClientContext 只在 ChannelConnected 事件里拿得到。
        PubSub_SubscribeChannelConnected(instance->context->pubSub, &RdpWorker::handleChannelConnected);
        // 试过再挂一个自己的订阅者打日志，**它一次都不触发**（FreeRDP 自己那个
        // 显然在工作，否则 GFX 画面根本出不来）。不留一个不工作的钩子在这儿。
        PubSub_SubscribeChannelDisconnected(instance->context->pubSub,
                                             freerdp_client_OnChannelDisconnectedEventHandler);

        instance->PreConnect = &RdpWorker::handlePreConnect;
        instance->PostConnect = &RdpWorker::handlePostConnect;
        instance->VerifyCertificateEx = &RdpWorker::handleVerifyCertificateEx;

        if (!freerdp_connect(instance)) {
            connectError = freerdp_get_last_error(instance->context);
            return false;
        }
        connectError = 0;
        return true;
    };

    bool connectSucceeded = connectOnce(false);
    const UINT32 firstError = connectError;
    qInfo() << "[rdpworker] 首次连接失败码" << firstError;
    // freerdp_get_last_error() 返回的是 MAKE_FREERDP_ERROR(CONNECT, ...) 的完整
    // 编码，不是裸的 ERRCONNECT_TLS_CONNECT_FAILED(8)——拿 8 去比较永远不相等。
    // 两个都接住，兼容不同 FreeRDP 版本/调用路径。
    const bool tlsFailure = firstError == FREERDP_ERROR_TLS_CONNECT_FAILED
                            || firstError == ERRCONNECT_TLS_CONNECT_FAILED;
    if (!connectSucceeded && tlsFailure && !m_stopRequested.load()) {
        qInfo() << "[rdpworker] 首次 TLS 握手失败，使用兼容 TLS 等级重试";
        m_cliprdr.store(nullptr);
        m_disp.store(nullptr);
        m_dispCapsSeen.store(false);
        m_settingsHandle.store(nullptr);
        m_context.store(nullptr);
        if (context != nullptr) {
            freerdp_client_context_free(context);
            context = nullptr;
        }
        instance = nullptr;
        connectError = 0;
        connectSucceeded = connectOnce(true);
        if (connectSucceeded)
            qInfo() << "[rdpworker] 兼容 TLS 重试成功";
    }

    if (!connectSucceeded) {
        QString message = tr("连接失败：%1")
                              .arg(QString::fromUtf8(freerdp_get_last_error_string(connectError)));
        // 用户手动指定过安全层时，失败大概率就是那个选择造成的——直接点出来，
        // 别让人对着"协议协商失败"去猜。Windows 默认就是"仅允许 NLA 连接"，
        // 强制 TLS/RDP 打过去必然被拒（拿 sdl-freerdp /sec:tls 对照过，报的是
        // 同一个 HYBRID_REQUIRED_BY_SERVER）。
        const QString securityMode =
            QSettings().value(QStringLiteral("remoteDesktop/rdpSecurity"), QStringLiteral("auto")).toString();
        if (securityMode != QStringLiteral("auto")) {
            message += tr("\n（设置里把 RDP 安全层强制成了「%1」。这台服务器可能不接受，"
                          "改回「自动协商」再试一次。）")
                           .arg(securityMode.toUpper());
        }
        emit errorOccurred(message);
        m_context.store(nullptr);
        if (context != nullptr)
            freerdp_client_context_free(context);
        emit disconnected();
        return;
    }

    rdpGdi *gdi = context->gdi;
    emit connected(gdi != nullptr ? gdi->width : 0, gdi != nullptr ? gdi->height : 0);

    while (!m_stopRequested.load() && !freerdp_shall_disconnect_context(context)) {
        HANDLE handles[MAXIMUM_WAIT_OBJECTS];
        const DWORD count = freerdp_get_event_handles(context, handles, MAXIMUM_WAIT_OBJECTS);
        if (count == 0)
            break; // 拿句柄失败，当连接已经坏掉处理

        // 50ms 超时，跟 VncWorker 的 30ms WaitForMessage 同一个道理：既要
        // 及时响应协议消息，也要定期醒来检查 m_stopRequested、把 GUI 线程
        // 排过来的键鼠事件发出去，不能用无超时的阻塞等待。
        const DWORD waitResult = WaitForMultipleObjects(count, handles, FALSE, 50);
        if (waitResult == WAIT_FAILED)
            break;
        if (!freerdp_check_event_handles(context))
            break; // 服务端断开，或者协议解析出错

        drainPendingInput(context);
        flushClipboardFormats();
        drainPendingUnicodeText(context);
        applyPendingDesktopSize();
    }

    // 见 gdi.h 里 rdp_context::gdi 字段的文档注释："必须在释放 rdpContext
    // 之前释放"——顺序不能换。
    if (context->gdi != nullptr)
        gdi_free(instance);
    freerdp_disconnect(instance);
    m_cliprdr.store(nullptr);
    m_disp.store(nullptr);
    m_context.store(nullptr);
    // freerdp_client_context_new() 建的要用配对的 free。
    freerdp_client_context_free(context);
    emit disconnected();
}
