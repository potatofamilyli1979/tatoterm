#pragma once

#include <QImage>
#include <QList>
#include <QMutex>
#include <QString>
#include <QThread>
#include <atomic>
#include <optional>

#include <rfb/rfbclient.h>

#include "core/proxyconfig.h"
#include "vnc/vncrelay.h"

// libvncclient 是纯 C 库，没有 GObject 那种"signals"/"slots"/"emit" 会跟
// Qt 宏冲突的字段名(不是 spice/spiceclient.h 需要严格 pimpl 隔离的那个
// 原因)，这个头文件可以直接包含 <rfb/rfbclient.h>。但这个类仍然是纯内部
// 实现细节，只被 vnc/vncclient.cpp 使用，不出现在任何公开头文件里——
// VncClient 对外暴露的接口跟 SpiceClient 一样是纯 Qt 类型。
//
// libvncclient 的连接/消息循环(rfbInitClient()/WaitForMessage()/
// HandleRFBServerMessage())是阻塞式 API，没有异步版本——直接在 GUI 线程
// 调用，连接一个不可达的地址会把整个界面卡住(最坏情况卡到 TCP 连接超时，
// 某些系统上能有几十秒到几分钟)。这个类直接继承 QThread、把 run() 实现
// 成这个阻塞循环本身，不走"QObject::moveToThread() + 事件循环"那一套——
// 那一套要求 run() 最终调 exec() 进入事件循环，而我们的循环本身就是
// 自驱动的(WaitForMessage 本身带超时)，混在一起容易在"循环内部同步调用
// processEvents() 等待自己发给自己的排队信号"这类细节上出错。GUI 线程要
// 发送鼠标/键盘事件、要求停止，走的是下面这几个线程安全的方法(原子标记/
// 加锁的输入队列)，不是 Qt 的排队槽调用。
class VncWorker : public QThread
{
    Q_OBJECT

public:
    struct ConnectParams
    {
        // 设置页"VNC · 压缩"那一项。Tight 走 JPEG 有损、省带宽；ZRLE 无损、
        // 省 CPU。默认 Tight，跟设计稿的默认值一致。
        enum class Encoding { Tight, Zrle };
        Encoding encoding = Encoding::Tight;
        // 设置页"VNC · 仅查看模式"。只挡出向输入，画面照收。
        bool viewOnly = false;

        QString host;
        quint16 port = 5900;
        QString password; // 空 = 不发送密码；服务端要求了但传空会认证失败
        // 代理（SOCKS5 / HTTP CONNECT）。**VNC 走本机中继**，见 vnc/vncrelay.h
        // ——libvncclient 没有代理 API 也不接受注入 socket。
        ProxyConfig proxy;
        // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
        QString proxyPassword;
    };

    explicit VncWorker(ConnectParams params, QObject *parent = nullptr);
    ~VncWorker() override;

    // 都是线程安全的，GUI 线程直接调，不用通过信号槽排队。
    void requestStop();
    // 鼠标位置事件只保留"最新一次"——旧的还没来得及发就被更新的位置覆盖掉
    // 没有意义(用户已经移动到别处了)，不像按键那样必须保序、不能丢。
    void queuePointerEvent(int x, int y, int buttonMask);
    void queueKeyEvent(quint32 keysym, bool down);
    // 本机剪贴板变了，把内容送去远端（RFB 的 ClientCutText）。跟输入事件
    // 一样排队让工作线程去发——rfbClient 只能在那个线程上碰。
    void queueClipboardText(const QString &text);

signals:
    void connected(int width, int height);
    // RFB ServerInit 里的桌面名（服务端自报，常见 "Ubuntu 22.04" 或主机名）。
    // 紧跟在 connected 之后发一次，没有就是空——见 core/remoteidentity.h。
    void serverDesktopName(QString name);
    void disconnected();
    void errorOccurred(QString message);
    // 每收完一整条 rfbFramebufferUpdate 消息(可能包含多个矩形)发一次完整
    // 帧，不是每个矩形都发——跟 SpiceClient::displayFrameChanged() 同样
    // "不做增量、发完整帧"的设计，见那边的注释，原因是一样的。
    void frameChanged(QImage frame);
    void cursorShapeChanged(QImage image, int hotspotX, int hotspotY);
    // 远端剪贴板里有新内容（RFB 的 ServerCutText）。要不要真的写进本机剪贴板
    // 由 VncClient 按剪贴板策略决定，worker 只负责把消息转上来。
    void clipboardTextReceived(QString text);

protected:
    void run() override;

private:
    static rfbBool handleMallocFrameBuffer(rfbClient *client);
    static void handleFinishedFrameBufferUpdate(rfbClient *client);
    static void handleGotCursorShape(rfbClient *client, int xhot, int yhot, int width, int height,
                                      int bytesPerPixel);
    static char *handleGetPassword(rfbClient *client);
    static void handleGotXCutText(rfbClient *client, const char *text, int len);

    void emitCurrentFrame();
    void drainPendingInput();

    struct PendingPointerEvent
    {
        int x = 0;
        int y = 0;
        int buttonMask = 0;
    };
    struct PendingKeyEvent
    {
        quint32 keysym = 0;
        bool down = false;
    };

    ConnectParams m_params;
    rfbClient *m_client = nullptr;
    // 代理模式下的本机中继。即使不在代理模式也一直存在（没启动就是空转，
    // 没有任何监听口）——requestStop() 里也要停它，做成成员比在 run() 里
    // 临时构造更好推。
    VncRelay m_relay;
    std::atomic<bool> m_stopRequested{false};

    QMutex m_inputMutex;
    std::optional<PendingPointerEvent> m_pendingPointer;
    QList<PendingKeyEvent> m_pendingKeys;
    // 待发给远端的剪贴板内容。只留最新一份——中间那几次复制没人再要了。
    std::optional<QString> m_pendingClipboard;
};
