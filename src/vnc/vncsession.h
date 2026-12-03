#pragma once

#include "core/proxyconfig.h"
#include "core/sessionview.h"

class VncClient;
class VncView;
class FloatingToolbar;
class CredentialStore;

// VncSession 需要的连接参数，由调用方(SessionWindow::createSessionForProfile)
// 从 ConnectionProfile 拼好后传进来——跟 SpiceConnectParams 是同一个模式。
struct VncConnectParams
{
    QString host;
    quint16 port = 5900;
    QString credentialRef; // 系统密钥链里保存的密码条目 key，空 = 不需要密码
    QString displayName;   // tab 标题；空则用 host
    // 代理（SOCKS5 / HTTP CONNECT）。VNC 走本机中继，见 vnc/vncrelay.h。
    ProxyConfig proxy;
    // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
    QString proxyPassword;
};

// VNC 会话——把 VncClient(协议) + VncView(渲染/输入) + FloatingToolbar
// (全屏/断开)组装成一个 SessionView。VNC 没有 USB 重定向/目录映射这类
// SPICE 专属的扩展功能，工具条比 SpiceSession 的简单，只有全屏和断开两个
// 通用动作。密码从系统密钥链异步加载完成之后才真正发起连接，跟
// SpiceSession 同样的道理(qtkeychain 的读取是异步 job)。
class VncSession : public SessionView
{
    Q_OBJECT

public:
    explicit VncSession(const VncConnectParams &params, CredentialStore *credentials,
                        QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Vnc; }
    QString tabTitle() const override { return m_title; }
    ConnectionState state() const override { return m_state; }
    RemoteIdentity remoteIdentity() const override { return m_identity; }
    void releaseCapture() override;
    void setRenderingPaused(bool paused) override;
    void notifyFullscreenChanged() override;
    void disconnectSession() override;
    bool supportsBackgroundKeepAlive() const override { return false; }

private slots:
    void handleConnected(int width, int height);
    void handleDisconnected();
    void handleError(const QString &message);
    void toggleFullscreen();

private:
    void setState(ConnectionState state);
    void startConnect(const QString &password);

    VncConnectParams m_params;
    CredentialStore *m_credentials = nullptr;
    VncClient *m_client = nullptr;
    VncView *m_view = nullptr;
    FloatingToolbar *m_toolbar = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    // VNC 能拿到的远端标识：ServerInit 的 desktop name + 分辨率。
    RemoteIdentity m_identity;
};
