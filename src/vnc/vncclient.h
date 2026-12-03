#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <memory>

#include "core/proxyconfig.h"

// GUI 线程侧的门面——真正的 libvncclient 操作全部在独立线程(VncWorker，
// 见 vncworker.h 顶部注释：libvncclient 的连接/消息循环是阻塞式 API，
// 不能直接在 GUI 线程跑)上进行。这个类只负责把 GUI 线程发起的操作转发
// 给工作线程、把工作线程发回的信号原样转发成自己的信号，调用方(VncView/
// VncSession)完全不需要关心背后有一个线程，用法跟 SpiceClient 一致。
class VncClient : public QObject
{
    Q_OBJECT

public:
    struct ConnectParams
    {
        QString host;
        quint16 port = 5900;
        QString password; // 空 = 不发送密码
        // 代理（SOCKS5 / HTTP CONNECT）。VNC 走本机中继，见 vnc/vncrelay.h 的
        // 说明（libvncclient 没有代理 API 也不接受注入 socket）。
        ProxyConfig proxy;
        // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
        QString proxyPassword;
    };

    explicit VncClient(QObject *parent = nullptr);
    ~VncClient() override;

    void connectToHost(const ConnectParams &params);
    // 阻塞到工作线程真正退出为止(最多约一个 WaitForMessage 超时的时长，
    // 30ms 量级)，析构函数会调用这个方法，调用方不需要在析构前手动调用。
    void disconnectFromHost();

    void sendPointerEvent(int x, int y, int buttonMask);
    void sendKeyEvent(quint32 keysym, bool down);

private slots:
    // 本机剪贴板变了 -> 送去远端（受剪贴板策略约束）。
    void handleLocalClipboardChanged();

public:

signals:
    void connected(int width, int height);
    // 转自 VncWorker：RFB ServerInit 的 desktop name（可能为空）。
    void serverDesktopName(const QString &name);
    void disconnected();
    void errorOccurred(const QString &message);
    void frameChanged(const QImage &frame);
    void cursorShapeChanged(const QImage &image, int hotspotX, int hotspotY);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    // 防回环：我们把远端来的内容写进本机剪贴板时会触发 dataChanged，不挡的话
    // 会原样再送回远端。
    bool m_applyingRemoteClipboard = false;
};
