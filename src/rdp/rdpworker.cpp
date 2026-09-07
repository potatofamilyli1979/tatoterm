#include "rdp/rdpworker.h"

#include <QMutexLocker>
#include <QSettings>

#include <freerdp/codec/color.h>
#include <freerdp/settings.h>

namespace
{
// freerdp_new() 支持"客户端自定义 context 结构体"这个机制(见
// freerdp.h 里 rdp_freerdp::context 字段的文档注释)：把 instance->ContextSize
// 设成自己这个结构体的大小(要求 rdpContext 是第一个成员)，freerdp_context_new()
// 就会按这个大小分配、返回的 instance->context 实际指向的就是这个结构体，
// 回调里把 rdpContext* 往回强转成这个类型就能取到 worker 指针——比
// VncWorker 那种额外 rfbClientSetClientData()/tag 指针的做法更贴合库自己
// 设计的机制，不需要自己另外维护一份关联表。
struct RdpClientContext
{
    rdpContext context; // 必须是第一个成员，见上面注释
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

RdpWorker::RdpWorker(ConnectParams params, QObject *parent) : QThread(parent), m_params(std::move(params)) {}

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
    freerdp *instance = freerdp_new();
    if (instance == nullptr) {
        emit errorOccurred(QStringLiteral("初始化 FreeRDP 实例失败"));
        emit disconnected();
        return;
    }

    // 见文件顶部 RdpClientContext 的注释：这行必须在 freerdp_context_new()
    // 之前设置，否则库会按 sizeof(rdpContext) 分配，取不到我们自己挂的
    // worker 指针。
    instance->ContextSize = sizeof(RdpClientContext);
    if (!freerdp_context_new(instance)) {
        emit errorOccurred(QStringLiteral("初始化 FreeRDP 连接上下文失败"));
        freerdp_free(instance);
        emit disconnected();
        return;
    }

    auto *clientContext = reinterpret_cast<RdpClientContext *>(instance->context);
    clientContext->worker = this;
    m_context.store(&clientContext->context);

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
    graphics_register_pointer(clientContext->context.graphics, &pointerPrototype);

    rdpSettings *settings = clientContext->context.settings;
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
    // RDPGFX(动态虚拟通道图形管线)先不接——需要额外注册 ChannelConnected
    // pubsub 回调去驱动 gdi_graphics_pipeline_init()，属于 Phase 4 路线图
    // 没点名的加分项(见 docs/ARCHITECTURE.md)，关掉之后服务端会退回传统
    // bitmap/surface-bits 更新路径，只靠上面 PostConnect 里的 gdi_init()
    // 就能正常收到画面，不需要额外接线。
    freerdp_settings_set_bool(settings, FreeRDP_SupportGraphicsPipeline, FALSE);
    // 三种安全层都打开，让库自己按服务端支持情况协商(NLA 优先，退化到
    // TLS/RDP)，跟 xfreerdp 的默认行为一致。
    freerdp_settings_set_bool(settings, FreeRDP_RdpSecurity, TRUE);
    freerdp_settings_set_bool(settings, FreeRDP_TlsSecurity, TRUE);
    freerdp_settings_set_bool(settings, FreeRDP_NlaSecurity, TRUE);

    instance->PostConnect = &RdpWorker::handlePostConnect;
    instance->VerifyCertificateEx = &RdpWorker::handleVerifyCertificateEx;

    if (!freerdp_connect(instance)) {
        const UINT32 errorCode = freerdp_get_last_error(instance->context);
        emit errorOccurred(QStringLiteral("连接失败：%1")
                                .arg(QString::fromUtf8(freerdp_get_last_error_string(errorCode))));
        m_context.store(nullptr);
        freerdp_context_free(instance);
        freerdp_free(instance);
        emit disconnected();
        return;
    }

    rdpGdi *gdi = clientContext->context.gdi;
    emit connected(gdi != nullptr ? gdi->width : 0, gdi != nullptr ? gdi->height : 0);

    while (!m_stopRequested.load() && !freerdp_shall_disconnect_context(&clientContext->context)) {
        HANDLE handles[MAXIMUM_WAIT_OBJECTS];
        const DWORD count = freerdp_get_event_handles(&clientContext->context, handles, MAXIMUM_WAIT_OBJECTS);
        if (count == 0)
            break; // 拿句柄失败，当连接已经坏掉处理

        // 50ms 超时，跟 VncWorker 的 30ms WaitForMessage 同一个道理：既要
        // 及时响应协议消息，也要定期醒来检查 m_stopRequested、把 GUI 线程
        // 排过来的键鼠事件发出去，不能用无超时的阻塞等待。
        const DWORD waitResult = WaitForMultipleObjects(count, handles, FALSE, 50);
        if (waitResult == WAIT_FAILED)
            break;
        if (!freerdp_check_event_handles(&clientContext->context))
            break; // 服务端断开，或者协议解析出错

        drainPendingInput(&clientContext->context);
    }

    // 见 gdi.h 里 rdp_context::gdi 字段的文档注释："必须在释放 rdpContext
    // 之前释放"——顺序不能换。
    if (clientContext->context.gdi != nullptr)
        gdi_free(instance);
    freerdp_disconnect(instance);
    m_context.store(nullptr);
    freerdp_context_free(instance);
    freerdp_free(instance);
    emit disconnected();
}
