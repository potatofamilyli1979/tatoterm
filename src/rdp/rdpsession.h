#pragma once

#include "core/proxyconfig.h"
#include "core/sessionview.h"

class RdpClient;
class RdpView;
class FloatingToolbar;
class CredentialStore;
class TrustStore;

// RdpSession 需要的连接参数，由调用方(SessionWindow::createSessionForProfile)
// 从 ConnectionProfile 拼好后传进来——跟 SpiceConnectParams/VncConnectParams
// 是同一个模式。username 支持"DOMAIN\用户名"写法(RDP 天然需要账号，
// ConnectionProfile 目前没有单独的 domain 字段，见 startConnect() 的解析)。
struct RdpConnectParams
{
    QString host;
    quint16 port = 3389;
    QString username;      // 可以是"用户名"或"DOMAIN\用户名"
    QString credentialRef; // 系统密钥链里保存的密码条目 key，空 = 不需要密码
    QString displayName;   // tab 标题；空则用 host
    // 代理（SOCKS5 / HTTP CONNECT）。用的是 FreeRDP 自带的传输层代理支持，
    // 见 rdpworker.cpp 的 applyProxySettings()。
    ProxyConfig proxy;
    // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
    QString proxyPassword;
};

// RDP 会话——把 RdpClient(协议) + RdpView(渲染/输入) + FloatingToolbar
// (全屏/断开)组装成一个 SessionView，结构跟 VncSession 完全一致。密码从
// 系统密钥链异步加载完成之后才真正发起连接(qtkeychain 的读取是异步 job，
// 见 SpiceSession/VncSession 同一处的 QPointer 守护注释)。
class RdpSession : public SessionView
{
    Q_OBJECT

public:
    explicit RdpSession(const RdpConnectParams &params, CredentialStore *credentials, TrustStore *trustStore,
                        QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Rdp; }
    QString tabTitle() const override { return m_title; }
    ConnectionState state() const override { return m_state; }
    RemoteIdentity remoteIdentity() const override { return m_identity; }
    void releaseCapture() override;
    void setRenderingPaused(bool paused) override;
    void notifyFullscreenChanged() override;
    void disconnectSession() override;
    bool supportsCtrlAltDelete() const override { return true; }
    bool supportsBackgroundKeepAlive() const override { return false; }

private slots:
    void handleConnected(int width, int height);
    void handleDisconnected();
    void handleError(const QString &message);
    void toggleFullscreen();
    // BlockingQueuedConnection 链路的最后一跳(worker 线程 -> RdpClient ->
    // 这里，见 rdpworker.h 里 certificateVerificationRequested() 的完整
    // 注释)——同步执行，可以安全地弹模态对话框、直接把结果写进
    // *outAccepted，调用方(还在 worker 线程里等着)拿到这个值就返回了。
    void handleCertificateVerification(const QString &host, quint16 port, const QString &commonName,
                                        const QString &fingerprint, bool *outAccepted);

private:
    void setState(ConnectionState state);
    void startConnect(const QString &password);
    void scheduleFullscreenResolution();

    RdpConnectParams m_params;
    CredentialStore *m_credentials = nullptr;
    TrustStore *m_trustStore = nullptr;
    RdpClient *m_client = nullptr;
    RdpView *m_view = nullptr;
    FloatingToolbar *m_toolbar = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    int m_initialDesktopWidth = 1280;
    int m_initialDesktopHeight = 800;
    // 握手/证书回调里能拿到的远端标识（见 core/remoteidentity.h）。RDP 到
    // 此为止：服务端不会告诉我们它跑的是什么系统。
    RemoteIdentity m_identity;
};
