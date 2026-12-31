#pragma once

#include <QImage>
#include <QStringList>
#include <QList>
#include <QMutex>
#include <QString>
#include <QThread>
#include <atomic>

// freerdp/rail.h 里有一组 NIIF_* 枚举值(通知区气泡提示图标)，而 Windows SDK 的
// shellapi.h 把同样这几个名字定义成了宏，宏替换之后那几行变成 `0 = 0x00000000,`，
// 报 C2059。windows.h 一般是间接进来的(libssh 头 -> winsock2.h -> windows.h ->
// shellapi.h)：只要某个编译单元先碰到 libssh、再 include 本头文件，就必然中招——
// 实测是 moc 汇总文件(sshtestdialog 的 moc 排在 rdp 之前)。
// 跟 termwidget.h 里 `#undef small` 是同一类问题。本项目没有代码用这几个宏，
// RDP 侧用的是 FreeRDP 的 TS_RAIL_NIIF 枚举。
#ifdef NIIF_NONE
#undef NIIF_NONE
#undef NIIF_INFO
#undef NIIF_WARNING
#undef NIIF_ERROR
#undef NIIF_NOSOUND
#undef NIIF_LARGE_ICON
#endif

#include <freerdp/freerdp.h>

#include "core/proxyconfig.h"

#include <freerdp/client/cliprdr.h>
#include <freerdp/client/disp.h>
#include <freerdp/event.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/graphics.h>
#include <freerdp/input.h>
#include <winpr/synch.h>

// FreeRDP3 是纯 C 库，没有 GObject 那种会跟 Qt 宏冲突的字段名(已经检查过
// freerdp.h/gdi.h/input.h 没有 signals/slots/emit/foreach 这几个标识符)，
// 这个头文件可以直接包含 <freerdp/freerdp.h> 等——跟 vnc/vncworker.h 同一个
// 判断依据，不需要 spice 那种 pimpl 隔离。
//
// freerdp_connect() 本身是阻塞调用(完整握手/协商/登录走完才返回)，后续的
// 消息循环是 WinPR 的 Win32 风格等待句柄模型(freerdp_get_event_handles() +
// WaitForMultipleObjects() + freerdp_check_event_handles())，同样没有异步
// 版本——跟 VncWorker 一样的理由，直接继承 QThread、把 run() 实现成这个
// 阻塞流程本身。见 run() 内的详细顺序注释。
//
// 键鼠事件走一个统一的有序队列(不是 VncWorker 那种"指针位置只留最新一次"
// 的合并策略)——RDP 的鼠标事件是离散的(MOVE/BUTTON DOWN/BUTTON UP/WHEEL
// 分别是独立消息，不像 RFB 每次都带完整按钮状态)，按下和松开必须严格保序、
// 不能互相覆盖，所以跟按键事件一样一律入队、按顺序发送。
class RdpWorker : public QThread
{
    Q_OBJECT

public:
    struct ConnectParams
    {
        QString host;
        quint16 port = 3389;
        QString username;
        QString domain; // 从 "DOMAIN\用户名" 里拆出来，见 RdpSession::startConnect()
        QString password;
        int desktopWidth = 1280;
        int desktopHeight = 800;
        // 代理（SOCKS5 / HTTP CONNECT）。交给 FreeRDP 自带的传输层代理支持，
        // 见 rdpworker.cpp 里 applyProxySettings() 的注释。
        ProxyConfig proxy;
        // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有
        // credentialRef）；代理不要求认证时为空。
        QString proxyPassword;
    };

    explicit RdpWorker(ConnectParams params, QObject *parent = nullptr);
    ~RdpWorker() override;

    // 都是线程安全的，GUI 线程直接调，不用通过信号槽排队。
    void requestStop();
    void queueMouseEvent(quint16 flags, quint16 x, quint16 y);
    void queueKeyEvent(quint32 rdpScancode, bool down);
    // GUI 线程调用：把本机剪贴板文本交给 worker。真正的 cliprdr 协议发送在
    // worker 线程的 flushClipboardFormats() 里做，不能在这里碰 FreeRDP。
    void queueClipboardText(const QString &text);
    // 本机剪贴板图片（CF_DIB）。与文本互斥：新的文本会清掉图片，新的图片
    // 会清掉文本，避免远端看到上一轮内容。
    void queueClipboardImage(const QImage &image);
    // 本机剪贴板文件列表（绝对路径）。清掉文本/图片，发布
    // FileGroupDescriptorW；文件内容在远端请求时按需读取。
    void queueClipboardFiles(const QStringList &paths);
    // 全屏时通过 Display Control 通道请求新的远端桌面尺寸 / DPI 缩放。
    // 只在服务端支持动态分辨率时生效（Windows 8.1+；老服务端会忽略）。
    void requestDesktopSize(int width, int height, int scaleFactor);
    // 手动动作：把本机剪贴板文本当成 RDP Unicode 键盘输入直接打进远端，
    // 不经过 cliprdr。Wayland 下 QClipboard 可能读不到别的应用的剪贴板，
    // 或老服务端不请求本机剪贴板时，这条路径仍然可用。
    void queueUnicodeText(const QString &text);

signals:
    void connected(int width, int height);
    void disconnected();
    void errorOccurred(QString message);
    // 每收完一整批协议更新触发一次 EndPaint 就发一次完整帧，不做增量——
    // 跟 SpiceClient::displayFrameChanged()/VncWorker::frameChanged() 同样
    // "不做增量、发完整帧"的设计，原因见那两处的注释。
    void frameChanged(QImage frame);
    void cursorShapeChanged(QImage image, int hotspotX, int hotspotY);
    // 服务端要求隐藏指针(POINTER_SYSTEM_NULL/SetDefault)——RemoteDisplayView
    // 本地系统指针一直是隐藏的(见其构造函数 setCursor(Qt::BlankCursor))，
    // 这个信号触发的是"连叠加画的那个远端指针形状也一起不画了"，不是"改回
    // 显示本地系统指针"，跟 SpiceClient::cursorHidden() 是同一个语义。
    void cursorHidden();
    // 远端剪贴板文本，GUI 线程据此写回 QClipboard。
    void clipboardTextReceived(QString text);
    void clipboardImageReceived(QImage image);
    void clipboardFilesReceived(QStringList paths);

    // 证书指纹需要确认——只在"指纹变化"这种真正需要用户决策的情况下才会
    // 走到这一步(首次见到/没变化都在 GUI 线程那边直接判断，不会麻烦到
    // 这里，见 RdpSession::handleCertificateVerification() 的注释)。
    //
    // 这个信号必须用 Qt::BlockingQueuedConnection 连接——handleVerifyCertificateEx()
    // 是 FreeRDP 库同步调用的回调，必须同步返回 DWORD 决定连接是继续还是
    // 中断，没有"稍后处理"这个选项。outAccepted 是输出参数，receiver 在
    // GUI 线程(TrustStore 只能在那边查/写，SQLite 连接不能跨线程共用)把
    // 结果写回来，发信号这一侧(worker 线程)全程阻塞等着，跟等一次同步
    // RPC 调用是一回事。
    void certificateVerificationRequested(QString host, quint16 port, QString commonName, QString fingerprint,
                                           bool *outAccepted);

protected:
    void run() override;

private:
public:
    // **仅供自动化测试**回读协商之后的 rdpSettings（比如确认"网络质量=局域网"
    // 真的把 ConnectionType 设成了 LAN）。返回 rdpSettings*，声明成 void* 是
    // 为了不让 FreeRDP 的头顺着公开头传染出去。产品代码不要用。
    void *debugSettingsHandle() const { return m_settingsHandle.load(); }
    // 本次连接是否建立了 Display Control 通道（Win8.1+ 才支持动态改分辨率）。
    // GUI 线程调用；内部是原子量，不需要锁。
    bool hasDisplayControlChannel() const { return m_disp.load() != nullptr; }

private:
    static BOOL handlePreConnect(freerdp *instance);
    void applyUserSettings(freerdp *instance, rdpSettings *settings);
    // 代理设置。**必须在 freerdp_connect() 之前调**，它决定传输层怎么建连接。
    void applyProxySettings(rdpSettings *settings);
    void applySecuritySettings(rdpSettings *settings, bool legacyTls);
    static BOOL handlePostConnect(freerdp *instance);
    // cliprdr 的回调（都是 FreeRDP worker 线程）：
    //   MonitorReady：服务端通道就绪，发布本机支持的文本格式；
    //   ServerFormatList：远端剪贴板有哪些格式，若是 Unicode 文本就请求数据；
    //   ServerFormatDataRequest：远端要读本机剪贴板，回 UTF-16LE；
    //   ServerFormatDataResponse：远端返回的文本，解码后发信号给 GUI。
    static void handleChannelConnected(void *context, const ChannelConnectedEventArgs *e);
    void configureClipboard(CliprdrClientContext *clip);
    static UINT handleClipboardMonitorReady(CliprdrClientContext *context,
                                             const CLIPRDR_MONITOR_READY *monitorReady);
    static UINT handleClipboardServerCapabilities(CliprdrClientContext *context,
                                                   const CLIPRDR_CAPABILITIES *capabilities);
    static UINT handleClipboardServerFormatList(CliprdrClientContext *context,
                                                 const CLIPRDR_FORMAT_LIST *formatList);
    static UINT handleClipboardServerFormatListResponse(CliprdrClientContext *context,
                                                         const CLIPRDR_FORMAT_LIST_RESPONSE *response);
    static UINT handleClipboardServerFormatDataRequest(CliprdrClientContext *context,
                                                        const CLIPRDR_FORMAT_DATA_REQUEST *request);
    static UINT handleClipboardServerFormatDataResponse(CliprdrClientContext *context,
                                                         const CLIPRDR_FORMAT_DATA_RESPONSE *response);
    static UINT handleClipboardServerFileContentsRequest(CliprdrClientContext *context,
                                                          const CLIPRDR_FILE_CONTENTS_REQUEST *request);
    static UINT handleClipboardServerFileContentsResponse(CliprdrClientContext *context,
                                                           const CLIPRDR_FILE_CONTENTS_RESPONSE *response);
    static UINT handleDisplayControlCaps(DispClientContext *context, UINT32 maxNumMonitors,
                                          UINT32 maxMonitorAreaFactorA, UINT32 maxMonitorAreaFactorB);
    void applyPendingDesktopSize();
    void sendLocalClipboardFormats();
    void flushClipboardFormats();
    void drainPendingUnicodeText(rdpContext *context);
    QString localClipboardText() const;
    QImage localClipboardImage() const;
    struct LocalFile
    {
        QString path;
        QString name;
        qint64 size = 0;
    };
    QList<LocalFile> localClipboardFiles() const;
    QByteArray encodeLocalFileList() const;
    struct RemoteFile
    {
        QString name;
        QString path;
        qint64 size = 0;
        qint64 received = 0;
    };
    QList<RemoteFile> m_remoteFiles;
    int m_remoteFileIndex = -1;
    quint32 m_nextFileStreamId = 1;
    // streamId -> (listIndex, isSizeRequest)
    QHash<quint32, QPair<int, bool>> m_fileStreams;
    QString m_clipboardTempPath;
    // 是否已经给远端发过"客户端临时目录"(CB_TEMP_DIRECTORY)。文件剪贴板初始化
    // 序列里这一步在能力声明之后、格式列表之前；不发的话有些服务端（包括
    // Windows 的 cliprdr）不会向客户端通告文件列表格式。
    bool m_sentTempDirectory = false;
    // 服务端能力声明里的几个位。回能力声明时要按服务端支持的位来发：服务端说
    // CB_FILECLIP_NO_FILE_PATHS 而我们不回，它会认为客户端处理不了"只有文件名、
    // 没有路径"的文件列表，于是干脆不发 FileGroupDescriptorW。
    bool m_serverFileClip = false;
    bool m_serverFileClipNoFilePaths = false;
    bool m_serverHugeFile = false;
    void sendFileContentsRequest(int index, bool sizeRequest, qint64 offset, quint32 bytes);
    void startNextRemoteFile();
    void finishRemoteFileDownload();
    bool prepareRemoteFiles(const QByteArray &data);
    bool readLocalFileChunk(int index, qint64 offset, quint32 bytes, QByteArray *data, qint64 *size) const;
    void sendFileContentsFailure(const CLIPRDR_FILE_CONTENTS_REQUEST *request);
    static BOOL handleEndPaint(rdpContext *context);
    static BOOL handleDesktopResize(rdpContext *context);
    static DWORD handleVerifyCertificateEx(freerdp *instance, const char *host, UINT16 port,
                                            const char *commonName, const char *subject, const char *issuer,
                                            const char *fingerprint, DWORD flags);
    DWORD confirmCertificate(const QString &host, quint16 port, const QString &commonName,
                              const QString &fingerprint);

    // 指针(鼠标光标)形状——见 graphics.h 的 rdpPointer "原型注册"机制注释
    // (rdpworker.cpp 顶部)。New 在服务端推送一个新形状时解码一次存起来；
    // Set 在服务端要求"把这个形状设为当前指针"时把已解码的图像发出去；
    // Free 释放 New 里分配的资源；SetNull/SetDefault 都表示"这一刻不显示
    // 具体形状"，处理成一样。
    static BOOL handlePointerNew(rdpContext *context, rdpPointer *pointer);
    static void handlePointerFree(rdpContext *context, rdpPointer *pointer);
    static BOOL handlePointerSet(rdpContext *context, rdpPointer *pointer);
    static BOOL handlePointerSetNull(rdpContext *context);
    static BOOL handlePointerSetDefault(rdpContext *context);

    void emitCurrentFrame(rdpGdi *gdi);
    void drainPendingInput(rdpContext *context);

    struct PendingMouseEvent
    {
        quint16 flags = 0;
        quint16 x = 0;
        quint16 y = 0;
    };
    struct PendingKeyEvent
    {
        quint32 scancode = 0;
        bool down = false;
    };
    struct PendingInputEvent
    {
        bool isKey = false;
        PendingMouseEvent mouse;
        PendingKeyEvent key;
    };

    ConnectParams m_params;
    // requestStop() 可能在 freerdp_connect() 还卡在阻塞握手阶段时从 GUI
    // 线程被调用(比如用户手速很快点了断开)——这时候光设 m_stopRequested
    // 没用(run() 线程还没走到检查这个标记的消息循环里)，必须主动唤醒卡住
    // 的 freerdp_connect()，见 requestStop() 的实现。这个指针只在 run()
    // 里创建 context 之后才会被设置，requestStop() 读到 nullptr 说明连接
    // 还没真正开始，直接设停止标记即可。
    std::atomic<rdpContext *> m_context{nullptr};
    std::atomic<bool> m_stopRequested{false};
    // 见 debugSettingsHandle()。连上之后写一次，断开时清空。
    std::atomic<void *> m_settingsHandle{nullptr};

    QMutex m_inputMutex;
    QList<PendingInputEvent> m_pendingInput;

    std::atomic<CliprdrClientContext *> m_cliprdr{nullptr};
    std::atomic<DispClientContext *> m_disp{nullptr};
    std::atomic<bool> m_dispCapsSeen{false};
    QMutex m_displaySizeMutex;
    int m_requestedDesktopWidth = 0;
    int m_requestedDesktopHeight = 0;
    int m_requestedDesktopScale = 100;
    bool m_desktopSizePending = false;
    QMutex m_unicodeMutex;
    QString m_pendingUnicodeText;
    std::atomic<bool> m_clipboardDirty{false};
    mutable QMutex m_clipboardMutex;
    QString m_localClipboardText;
    QImage m_localClipboardImage;
    QList<LocalFile> m_localClipboardFiles;
    UINT32 m_requestedClipboardFormat = 0;
    enum class RequestedClipboardKind { None, Text, Image, FileList };
    RequestedClipboardKind m_requestedClipboardKind = RequestedClipboardKind::None;
};
