#pragma once

#include <QSize>

#include "core/proxyconfig.h"
#include "core/sessionview.h"

class QScreen;
class QTimer;
class QEvent;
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

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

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
    // 等显示区域（m_view）真正有了尺寸之后再发起首次连接：初始桌面尺寸取
    // 显示区域而不是整块屏幕。窗口一直没显示时 500ms 后兜底按屏幕尺寸连。
    void maybeStartInitialConnect();
    // desktopSizeOverride 非空时用于"服务端不支持动态分辨率"的自动重连：
    // 直接把新窗口尺寸当初始桌面尺寸重连，绕过设置里的静态尺寸。
    void startConnect(const QString &password, const QSize &desktopSizeOverride = QSize());
    // 窗口尺寸/全屏/屏幕变化后，等 100ms 让几何稳定再处理。
    void scheduleFullscreenResolution();
    // 计算当前窗口应请求的尺寸：支持 Display Control 就动态改，不支持就等
    // 尺寸稳定后重连（Win7/2008 R2 等）。
    void applyDesktopResolution();
    void reconnectWithDesktopSize(const QSize &size);
    // 会话窗口当前所在的屏幕（可以是扩展屏），不是主屏。
    QScreen *currentScreen() const;

    RdpConnectParams m_params;
    CredentialStore *m_credentials = nullptr;
    TrustStore *m_trustStore = nullptr;
    RdpClient *m_client = nullptr;
    RdpView *m_view = nullptr;
    FloatingToolbar *m_toolbar = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    QTimer *m_resolutionTimer = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    QTimer *m_connectDelayTimer = nullptr;
    QSize m_pendingReconnectSize;
    // 上一次请求/应用成功的远端桌面尺寸，用来避免重复请求和判断"是否真的
    // 需要为换分辨率重连"。
    QSize m_lastDesktopSize;
    // 首次连接/自动重连复用（密钥链只在首次连接时异步读取一次）；主动断开/
    // 销毁时随对象一起释放。
    QString m_sessionPassword;
    bool m_passwordReady = false;
    bool m_initialConnectStarted = false;
    bool m_reconnecting = false;
    bool m_screenChangeConnected = false;
    // 握手/证书回调里能拿到的远端标识（见 core/remoteidentity.h）。RDP 到
    // 此为止：服务端不会告诉我们它跑的是什么系统。
    RemoteIdentity m_identity;
};
