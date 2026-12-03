#include "vnc/vncsession.h"

#include <QDateTime>
#include <QDebug>
#include <QPointer>
#include <QVBoxLayout>

#include "core/credentialstore.h"
#include "remotedisplay/floatingtoolbar.h"
#include "vnc/vncclient.h"
#include "vnc/vncview.h"

VncSession::VncSession(const VncConnectParams &params, CredentialStore *credentials, QWidget *parent)
    : SessionView(parent), m_params(params), m_credentials(credentials)
{
    m_title = params.displayName.isEmpty() ? params.host : params.displayName;
    m_identity.protocol = SessionView::protocolCode(Protocol::Vnc);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_client = new VncClient(this);
    m_view = new VncView(m_client, this);
    // 缩放模式、抓取模式这些从 QSettings 读——设置页改完对**新建的会话**生效
    // （已经开着的 tab 不动，跟终端那边"改字体要新开 tab"是同一个约定）。
    m_view->applyDisplaySettings();
    layout->addWidget(m_view);
    setFocusProxy(m_view);

    // 键鼠抓取状态原样转发给外层——见 core/sessionview.h 里
    // SessionView::captureChanged 的注释。
    connect(m_view, &VncView::captureChanged, this, &VncSession::captureChanged);

    m_toolbar = new FloatingToolbar(this);
    m_toolbar->setTitle(m_title);
    m_toolbar->attachTo(m_view);
    connect(m_toolbar, &FloatingToolbar::fullscreenToggleRequested, this, &VncSession::toggleFullscreen);
    // 只发关闭请求，确认之后由 SessionWindow 断开，见 SpiceSession 构造函数里的注释。
    connect(m_toolbar, &FloatingToolbar::disconnectRequested, this, &SessionView::closeRequested);

    // 会话内"已断开/连接失败"提示条上的两个按钮，见 RemoteDisplayView::showEndedBar()。
    connect(m_view, &RemoteDisplayView::reconnectRequested, this, &SessionView::reconnectRequested);
    connect(m_view, &RemoteDisplayView::closeRequested, this, &SessionView::closeRequested);

    connect(m_client, &VncClient::connected, this, &VncSession::handleConnected);
    // 服务端自报的桌面名（见 vnc/vncworker.h 的 serverDesktopName）。紧跟在
    // connected 后面到，到了就补进远端标识。
    connect(m_client, &VncClient::serverDesktopName, this, [this](const QString &name) {
        if (name.isEmpty() || m_identity.desktopName == name)
            return;
        m_identity.desktopName = name;
        m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
        emit remoteIdentityChanged();
    });
    connect(m_client, &VncClient::disconnected, this, &VncSession::handleDisconnected);
    connect(m_client, &VncClient::errorOccurred, this, &VncSession::handleError);
    connect(m_client, &VncClient::frameChanged, m_view, &VncView::setFrame);
    connect(m_client, &VncClient::cursorShapeChanged, m_view, &VncView::setCursorShape);

    setState(ConnectionState::Connecting);

    if (!params.credentialRef.isEmpty() && m_credentials != nullptr) {
        // QPointer 守护：密钥链读取是异步 job，回调触发时这个 VncSession
        // 完全可能已经被用户关掉 tab 销毁了，见 SpiceSession 里同一个模式
        // 的注释。
        QPointer<VncSession> guard(this);
        m_credentials->load(params.credentialRef, [guard](bool ok, QString secret) {
            if (!guard)
                return;
            guard->startConnect(ok ? secret : QString());
        });
    } else {
        startConnect(QString());
    }
}

void VncSession::startConnect(const QString &password)
{
    m_view->hideEndedBar(); // 清掉上一次失败(如果有)留下的提示条
    VncClient::ConnectParams connectParams;
    connectParams.host = m_params.host;
    connectParams.port = m_params.port;
    connectParams.password = password;
    connectParams.proxy = m_params.proxy;
    connectParams.proxyPassword = m_params.proxyPassword;
    m_client->connectToHost(connectParams);
}

void VncSession::handleConnected(int width, int height)
{
    m_identity.width = width;
    m_identity.height = height;
    m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
    emit remoteIdentityChanged();
    setState(ConnectionState::Connected);
    m_toolbar->setConnected(true);
}

void VncSession::handleDisconnected()
{
    m_toolbar->setConnected(false);
    // 连接失败时 VncWorker 是先 errorOccurred 再 disconnected：已经是 Failed 就
    // 保持，见 SpiceSession::handleDisconnected() 的注释。
    if (m_state == ConnectionState::Failed)
        return;
    setState(ConnectionState::Closed);
    m_view->showEndedBar(tr("连接已断开"));
}

void VncSession::handleError(const QString &message)
{
    // Phase 5：见 SpiceSession::handleError() 的注释，同一套处理。
    setState(ConnectionState::Failed);
    m_toolbar->setConnected(false);
    m_view->showEndedBar(message);
    qWarning() << "[vncsession]" << message;
}

void VncSession::toggleFullscreen()
{
    // 真正的全屏切换是 SessionWindow 统一做的，见 core/sessionview.h 里
    // fullscreenToggleRequested() 的注释，跟 SpiceSession 完全一样的道理。
    emit fullscreenToggleRequested();
}

void VncSession::setRenderingPaused(bool paused)
{
    if (m_view != nullptr)
        m_view->setRenderingPaused(paused);
}

void VncSession::notifyFullscreenChanged()
{
    if (m_view != nullptr)
        m_view->handleWindowFullscreenChanged();
}

void VncSession::releaseCapture()
{
    m_view->releaseCapture();
}

void VncSession::disconnectSession()
{
    // 见 core/sessionview.h 里 disconnectSession() 的注释——跟 SpiceSession
    // 同一个模式：关 tab/关窗口之前主动断开一次，不指望析构函数兜底。
    m_client->disconnectFromHost();
}

void VncSession::setState(ConnectionState state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(m_state);
}
