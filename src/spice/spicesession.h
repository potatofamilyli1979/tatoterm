#pragma once

#include "core/proxyconfig.h"
#include "core/sessionview.h"

class SpiceClient;
class SpiceView;
class FloatingToolbar;
class CredentialStore;

// SpiceSession 需要的连接参数——由调用方(SessionWindow::createSessionForProfile)
// 从 ConnectionProfile 拼好后传进来。
struct SpiceConnectParams
{
    QString host;
    quint16 port = 0;
    quint16 tlsPort = 0;
    // 系统密钥链里保存的密码条目 key，空表示这次连接不需要密码(比如联调
    // 用的 disable-ticketing 测试端口)。
    QString credentialRef;
    QString displayName; // tab 标题；空则用 host
    // 代理。**SPICE 只支持 HTTP 代理**（走 spice-gtk 自带的 SpiceSession:proxy，
    // 见 spice/spiceclient.cpp 里 spiceProxyProblem() 的实测说明）。
    ProxyConfig proxy;
    // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
    QString proxyPassword;
};

// SPICE 会话——把 SpiceClient(协议) + SpiceView(渲染/输入) + FloatingToolbar
// (悬浮工具条:全屏/USB重定向/目录映射/断开) 组装成一个 SessionView。
//
// 密码从系统密钥链异步加载完成之后才真正发起连接——qtkeychain 的读取是
// 异步 job，不能假设它在构造函数返回前就已经完成。
class SpiceSession : public SessionView
{
    Q_OBJECT

public:
    explicit SpiceSession(const SpiceConnectParams &params, CredentialStore *credentials,
                          QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Spice; }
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
    void handleConnected();
    void handleDisconnected();
    void handleError(const QString &message);
    void toggleFullscreen();

private:
    void setState(ConnectionState state);
    void startConnect(const QString &password);

    SpiceConnectParams m_params;
    CredentialStore *m_credentials = nullptr;
    SpiceClient *m_client = nullptr;
    SpiceView *m_view = nullptr;
    FloatingToolbar *m_toolbar = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    // SPICE 能拿到的远端标识：画面分辨率 + guest agent 是否在线。其余一律
    // 拿不到——agent 也不提供 OS 查询（见 core/remoteidentity.h）。
    RemoteIdentity m_identity;
};
