#include "vnc/vncworker.h"

#include <QMutexLocker>

#include <cstdlib>
#include <cstring>

namespace
{
// rfbClientSetClientData()/rfbClientGetClientData() 用一个"tag"指针当 key
// 把我们自己的 VncWorker* 存进 rfbClient 里，回调函数(必须是普通 C 函数
// 指针，不能是成员函数/lambda-with-capture)里再用同一个 tag 取回来。tag
// 本身的值不重要，只要求全局唯一且在整个连接生命周期内地址不变——用一个
// 静态变量的地址就行，不需要真的往里面存什么东西。
char g_clientDataTag = 0;

VncWorker *workerFromClient(rfbClient *client)
{
    return static_cast<VncWorker *>(rfbClientGetClientData(client, &g_clientDataTag));
}
} // namespace

VncWorker::VncWorker(ConnectParams params, QObject *parent) : QThread(parent), m_params(std::move(params)) {}

VncWorker::~VncWorker()
{
    // run() 正常退出时已经会自己清理 m_client；这里只是兜底(比如 start()
    // 从来没被调用过就被析构这种边界情况)。QThread 的子类析构时如果线程
    // 还在跑是未定义行为，调用方(VncClient::disconnectFromHost())必须先
    // requestStop() + wait() 确认线程已经退出，这里不重复做等待。
    if (m_client != nullptr) {
        rfbClientCleanup(m_client);
        m_client = nullptr;
    }
}

void VncWorker::requestStop()
{
    m_stopRequested.store(true);
    // 中继也要停：它可能正卡在"等 libvncclient 连进来"或者搬运字节的循环里，
    // 那个循环不归 run() 管。
    m_relay.stop();
}

void VncWorker::queuePointerEvent(int x, int y, int buttonMask)
{
    QMutexLocker locker(&m_inputMutex);
    m_pendingPointer = PendingPointerEvent{x, y, buttonMask};
}

void VncWorker::queueClipboardText(const QString &text)
{
    QMutexLocker locker(&m_inputMutex);
    m_pendingClipboard = text;
}

void VncWorker::handleGotXCutText(rfbClient *client, const char *text, int len)
{
    auto *self = static_cast<VncWorker *>(rfbClientGetClientData(client, &g_clientDataTag));
    if (self == nullptr || text == nullptr || len <= 0)
        return;
    // 基础协议规定的是 Latin-1。不按 UTF-8 解——真是 Latin-1 的时候按 UTF-8
    // 解会得到一堆替换字符，而按 Latin-1 解 UTF-8 内容至少还能看出是乱码。
    emit self->clipboardTextReceived(QString::fromLatin1(text, len));
}

void VncWorker::queueKeyEvent(quint32 keysym, bool down)
{
    QMutexLocker locker(&m_inputMutex);
    m_pendingKeys.append(PendingKeyEvent{keysym, down});
}

void VncWorker::drainPendingInput()
{
    if (m_client == nullptr)
        return;

    QMutexLocker locker(&m_inputMutex);
    std::optional<PendingPointerEvent> pointerEvent;
    m_pendingPointer.swap(pointerEvent);
    QList<PendingKeyEvent> keyEvents;
    keyEvents.swap(m_pendingKeys);
    std::optional<QString> clipboard;
    m_pendingClipboard.swap(clipboard);
    locker.unlock();

    // 剪贴板不受"仅查看模式"影响：仅查看说的是不要用键鼠去操作远端，跟
    // "把本机复制的文字送过去"不是一回事，后者由剪贴板策略单独管。
    if (clipboard.has_value()) {
        const QByteArray utf8 = clipboard->toUtf8();
        // 先试扩展的 UTF-8 版本，服务端不支持时库会返回失败，再退回基础
        // 协议的 Latin-1 版本。
        if (!SendClientCutTextUTF8(m_client, const_cast<char *>(utf8.constData()), utf8.size())) {
            const QByteArray latin1 = clipboard->toLatin1();
            SendClientCutText(m_client, const_cast<char *>(latin1.constData()), latin1.size());
        }
    }

    // 调库函数(涉及 socket 写)的时候不持锁——持锁期间只做"把队列搬空"这一
    // 件事，尽量缩短临界区，不让 GUI 线程排队写入时等太久。
    // 仅查看模式：事件照常入队、照常取走(不然队列会越积越多)，但一律不往
    // 外发。挡在这一层而不是在 VncView 里不产生事件——本地的指针叠加、抓取
    // 状态那些还得照常工作，只是不影响远端。
    if (m_params.viewOnly)
        return;

    if (pointerEvent.has_value())
        SendPointerEvent(m_client, pointerEvent->x, pointerEvent->y, pointerEvent->buttonMask);
    for (const PendingKeyEvent &ev : keyEvents)
        SendKeyEvent(m_client, ev.keysym, ev.down ? TRUE : FALSE);
}

rfbBool VncWorker::handleMallocFrameBuffer(rfbClient *client)
{
    if (client->frameBuffer != nullptr)
        free(client->frameBuffer);
    const size_t size = static_cast<size_t>(client->width) * static_cast<size_t>(client->height) * 4;
    client->frameBuffer = static_cast<uint8_t *>(malloc(size));
    return client->frameBuffer != nullptr ? TRUE : FALSE;
}

void VncWorker::handleFinishedFrameBufferUpdate(rfbClient *client)
{
    if (VncWorker *worker = workerFromClient(client))
        worker->emitCurrentFrame();
}

void VncWorker::emitCurrentFrame()
{
    if (m_client == nullptr || m_client->frameBuffer == nullptr)
        return;
    // frameBuffer 的内存布局在 run() 里配置 client->format 的时候就故意
    // 对齐成跟 QImage::Format_RGB32 一致(小端 B,G,R,X)，不需要再做一次
    // 逐像素转换，直接包一份深拷贝的 QImage。
    QImage frame = QImage(m_client->frameBuffer, m_client->width, m_client->height, m_client->width * 4,
                          QImage::Format_RGB32)
                       .copy();
    // 但那个 X 字节 libvncclient 不管(depth=24，解码只写 B,G,R)，内容是 0 或者
    // 随机值，而 Format_RGB32 约定最高字节**必须是 0xFF**。Qt 往 ARGB 的窗口
    // 缓冲上画 RGB32 时认定它不透明、直接整块拷贝，这个字节就原样成了 alpha。
    // Linux 上窗口本身不透明，alpha 被忽略看不出来；Windows 上主窗口是带阴影的
    // 半透明分层窗口，alpha=0 的像素就真透明了，画面花、透出下面的程序。
    // 拷贝本来就是整帧的，顺手补一遍，开销跟那次拷贝同一个量级。
    const int width = frame.width();
    for (int y = 0; y < frame.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(frame.scanLine(y));
        for (int x = 0; x < width; ++x)
            line[x] |= 0xff000000u;
    }
    emit frameChanged(frame);
}

void VncWorker::handleGotCursorShape(rfbClient *client, int xhot, int yhot, int width, int height,
                                      int bytesPerPixel)
{
    VncWorker *worker = workerFromClient(client);
    if (worker == nullptr || width <= 0 || height <= 0)
        return;
    Q_UNUSED(bytesPerPixel); // 已知是 4——我们自己在 run() 里把 format 定成了 32bpp

    // rcSource 是跟 frameBuffer 同一套像素格式的颜色数据(width*height*4
    // 字节)，rcMask 是分开的一份逐像素透明度遮罩(width*height 字节，
    // 0=透明/非0=不透明的硬边遮罩，不是渐变 alpha)——libvncclient 的
    // RichCursor 解码就是这两块拼起来用，这里手动合成一份 ARGB32 QImage。
    QImage image(width, height, QImage::Format_ARGB32);
    const uint8_t *colorSrc = client->rcSource;
    const uint8_t *maskSrc = client->rcMask;
    for (int y = 0; y < height; ++y) {
        auto *destLine = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const int idx = y * width + x;
            const uint8_t *px = colorSrc + static_cast<size_t>(idx) * 4;
            const uint8_t alpha = maskSrc[idx] != 0 ? 0xff : 0x00;
            destLine[x] = qRgba(px[2], px[1], px[0], alpha);
        }
    }
    emit worker->cursorShapeChanged(image, xhot, yhot);
}

char *VncWorker::handleGetPassword(rfbClient *client)
{
    VncWorker *worker = workerFromClient(client);
    if (worker == nullptr)
        return nullptr;
    // 文档明确说了:GetPassword 返回的指针用完会被库自己 free()，必须用
    // malloc 系的函数分配(strdup 内部就是 malloc)，不能返回指向 QString
    // 内部数据或者栈上临时对象的指针。
    return strdup(worker->m_params.password.toUtf8().constData());
}

void VncWorker::run()
{
    m_client = rfbGetClient(8, 3, 4); // 32bpp truecolor，跟下面手动指定的 format 配套
    rfbClientSetClientData(m_client, &g_clientDataTag, this);
    m_client->MallocFrameBuffer = &VncWorker::handleMallocFrameBuffer;
    m_client->FinishedFrameBufferUpdate = &VncWorker::handleFinishedFrameBufferUpdate;
    m_client->GotCursorShape = &VncWorker::handleGotCursorShape;
    m_client->GetPassword = &VncWorker::handleGetPassword;
    // 远端 -> 本机的剪贴板。RFB 的 ServerCutText 在基础协议里是 Latin-1 的；
    // 服务端支持扩展时 libvncclient 会改走 GotXCutTextUTF8，这里两个都接上，
    // 各自按对应编码解。
    m_client->GotXCutText = &VncWorker::handleGotXCutText;
    // 让服务端把光标形状单独发给我们(GotCursorShape)，不要烘到画面像素
    // 里——这样才能在 VncView 里跟其它协议一样做"形状来自远端、位置用本地
    // 鼠标坐标"的零延迟指针叠加(见 RemoteDisplayView 的设计)。
    m_client->appData.useRemoteCursor = TRUE;

    // 编码/压缩档位。libvncclient 的 appData 直接就是 vncviewer 命令行那套
    // 参数，encodingsString 是按优先级排的编码名列表，服务端从里面挑第一个
    // 它支持的。**必须在 rfbInitClient() 之前设**——握手时就要把编码列表发
    // 出去。字符串是常量字面量，库只存指针不拷贝，所以不能用局部缓冲。
    //
    // 两档对应设置页那两项：
    //   tight  Tight + JPEG，压缩级 6、质量 6——广域网/带宽紧张时明显更省
    //   zrle   ZRLE，纯无损 zlib，CPU 便宜、画质无损，局域网更合适
    switch (m_params.encoding) {
    case ConnectParams::Encoding::Zrle:
        m_client->appData.encodingsString = "zrle copyrect hextile raw";
        m_client->appData.enableJPEG = FALSE;
        m_client->appData.compressLevel = 6;
        break;
    case ConnectParams::Encoding::Tight:
        m_client->appData.encodingsString = "tight copyrect hextile zrle raw";
        m_client->appData.enableJPEG = TRUE;
        m_client->appData.compressLevel = 6;
        m_client->appData.qualityLevel = 6;
        break;
    }

    // 显式指定像素格式，跟 QImage::Format_RGB32 的内存布局(小端 B,G,R,X)
    // 完全对齐——这样 frameBuffer/rcSource 拿到手就能直接包一份 QImage，
    // 不需要再按 redShift/greenShift/blueShift 做一次逐像素的格式转换。
    m_client->format.bitsPerPixel = 32;
    m_client->format.depth = 24;
    m_client->format.redShift = 16;
    m_client->format.greenShift = 8;
    m_client->format.blueShift = 0;
    m_client->format.redMax = 255;
    m_client->format.greenMax = 255;
    m_client->format.blueMax = 255;
    m_client->format.trueColour = TRUE;
    m_client->format.bigEndian = FALSE;

    // 代理模式：libvncclient 只会连 client->serverHost:serverPort（它没有代理
    // API，也不接受外部注入 socket，见 vnc/vncrelay.h 里的实测记录），所以把
    // 这两个指向本机中继，真实目标由中继经代理去连。
    //
    // **serverHost 只能填 127.0.0.1**，这也是这个方案唯一的代价：TLS 服务端
    // 要做证书主机名校验时（VeNCrypt/X509）会对不上，明文/AnonTLS 的 VNC
    // 不受影响。
    QString connectHost = m_params.host;
    quint16 connectPort = m_params.port;
    if (m_params.proxy.isEnabled()) {
        const quint16 relayPort =
            m_relay.start(m_params.proxy, m_params.proxyPassword, m_params.host, m_params.port);
        if (relayPort == 0) {
            emit errorOccurred(tr("无法启动本机代理中继：%1").arg(m_relay.lastError()));
            emit disconnected();
            return;
        }
        qInfo() << "[vncworker] 经代理连接:" << m_params.proxy.describe() << "->" << m_params.host
                << m_params.port << "（本机中继端口" << relayPort << "）";
        connectHost = QStringLiteral("127.0.0.1");
        connectPort = relayPort;
    }

    const QByteArray connectHostUtf8 = connectHost.toUtf8();
    m_client->serverHost = strdup(connectHostUtf8.constData());
    m_client->serverPort = connectPort;

    if (!rfbInitClient(m_client, nullptr, nullptr)) {
        // rfbInitClient() 失败时库文档明确说了它会自己调 rfbClientCleanup()
        // 释放 client——这里绝不能再对 m_client 调 rfbClientCleanup()，
        // 会 double free。
        m_client = nullptr;
        // 中继那边拨号失败的真实原因（代理认证错、目标不可达）比 libvncclient
        // 那句笼统的"连接失败"有用得多，优先报它。
        const QString relayError = m_relay.lastError();
        emit errorOccurred(relayError.isEmpty() ? tr("连接失败(地址不可达、握手失败，或者密码被拒绝)")
                                                : tr("通过代理连接失败：%1").arg(relayError));
        emit disconnected();
        return;
    }

    emit connected(m_client->width, m_client->height);
    // ServerInit 的 desktop name——VNC 是这三块里唯一会自报"我是谁"的协议。
    // libvncclient 把它解析到 client->desktopName，没有就是 nullptr。
    if (m_client->desktopName != nullptr)
        emit serverDesktopName(QString::fromUtf8(m_client->desktopName));

    while (!m_stopRequested.load()) {
        const int result = WaitForMessage(m_client, 30000); // 30ms
        if (result < 0)
            break; // socket 错误
        if (result > 0 && !HandleRFBServerMessage(m_client))
            break; // 服务端断开连接，或者协议解析出错
        // 不管这一轮有没有真的收到服务端消息，都趁这个间隙把 GUI 线程排
        // 过来的鼠标/键盘事件发出去——见类注释，这个循环是自驱动的，不依赖
        // Qt 事件循环，所以用一个有超时的阻塞调用(WaitForMessage)自然地
        // 让出时间片，而不是永远卡在没有超时的阻塞读上。
        drainPendingInput();
    }

    if (m_client != nullptr) {
        rfbClientCleanup(m_client);
        m_client = nullptr;
    }
    // 中继这时已经没用了（连接都结束了），停掉它——它可能还在等连接/搬运。
    m_relay.stop();
    emit disconnected();
}
