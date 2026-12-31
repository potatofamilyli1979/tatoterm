#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <memory>

#include "core/proxyconfig.h"

// GUI 线程侧的门面——真正的 FreeRDP 操作全部在独立线程(RdpWorker，见
// rdpworker.h 顶部注释：FreeRDP 的连接/消息循环是阻塞式 API，不能直接在
// GUI 线程跑)上进行。用法跟 SpiceClient/VncClient 完全一致，调用方
// (RdpView/RdpSession)不需要关心背后有一个线程。
class RdpClient : public QObject
{
    Q_OBJECT

public:
    struct ConnectParams
    {
        QString host;
        quint16 port = 3389;
        QString username;
        QString domain;
        QString password;
        int desktopWidth = 1280;
        int desktopHeight = 800;
        // 代理（SOCKS5 / HTTP CONNECT），见 rdpworker.h 里同名字段的注释。
        ProxyConfig proxy;
        QString proxyPassword;
    };

    explicit RdpClient(QObject *parent = nullptr);
    ~RdpClient() override;

    void connectToHost(const ConnectParams &params);
    // 阻塞到工作线程真正退出为止，析构函数会调用这个方法，调用方不需要在
    // 析构前手动调用——跟 VncClient::disconnectFromHost() 同一个模式。
    void disconnectFromHost();

    void sendMouseEvent(quint16 flags, quint16 x, quint16 y);
    void sendKeyEvent(quint32 rdpScancode, bool down);
    // 全屏/窗口尺寸变化时通过 RDP Display Control 请求远端桌面尺寸与 DPI。
    void requestDesktopSize(int width, int height, int scaleFactor);
    // 当前连接的服务端是否建立了 Display Control 通道（Win8.1+ 支持动态改
    // 分辨率；Win7/2008 R2 没有这条通道，只能重连才能换分辨率）。
    bool displayControlAvailable() const;
    // Wayland/老服务端剪贴板兜底：把本机剪贴板文本作为 Unicode 键盘输入
    // 直接送到远端。必须由用户显式触发（工具栏按钮），不做自动轮询。
    void sendLocalClipboardText();
    // 仅供自动化测试，见 RdpWorker::debugSettingsHandle()。
    void *debugSettingsHandle() const;

signals:
    void connected(int width, int height);
    void disconnected();
    void errorOccurred(const QString &message);
    void frameChanged(const QImage &frame);
    void cursorShapeChanged(const QImage &image, int hotspotX, int hotspotY);
    void cursorHidden();
    // 原样转发自 RdpWorker::certificateVerificationRequested()——worker 线程
    // 到这个类的那一跳已经是 BlockingQueuedConnection 了(见 .cpp)，这里到
    // RdpSession 那一跳双方都在 GUI 线程，用普通 connect() 自动退化成
    // DirectConnection(同步调用)就够，不需要再指定一次 BlockingQueued。
    void certificateVerificationRequested(const QString &host, quint16 port, const QString &commonName,
                                           const QString &fingerprint, bool *outAccepted);

private slots:
    // BlockingQueuedConnection 的目标槽——不直接"信号连信号"，用一个显式
    // 槽函数转发更清楚，也不用担心指针参数在信号直连信号时的元类型细节。
    void handleWorkerCertificateVerificationRequested(QString host, quint16 port, QString commonName,
                                                       QString fingerprint, bool *outAccepted);
    void handleLocalClipboardChanged();
    void handleRemoteClipboardText(const QString &text);
    void handleRemoteClipboardImage(const QImage &image);
    void handleRemoteClipboardFiles(const QStringList &paths);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
