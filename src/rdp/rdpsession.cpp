#include "rdp/rdpsession.h"

#include <QDebug>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include "core/credentialstore.h"
#include "core/truststore.h"
#include "rdp/rdpclient.h"
#include "rdp/rdpview.h"
#include "remotedisplay/floatingtoolbar.h"

RdpSession::RdpSession(const RdpConnectParams &params, CredentialStore *credentials, TrustStore *trustStore,
                       QWidget *parent)
    : SessionView(parent), m_params(params), m_credentials(credentials), m_trustStore(trustStore)
{
    m_title = params.displayName.isEmpty() ? params.host : params.displayName;

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_client = new RdpClient(this);
    m_view = new RdpView(m_client, this);
    // 缩放模式、抓取模式这些从 QSettings 读——设置页改完对**新建的会话**生效
    // （已经开着的 tab 不动，跟终端那边"改字体要新开 tab"是同一个约定）。
    m_view->applyDisplaySettings();
    layout->addWidget(m_view);
    setFocusProxy(m_view);

    // 键鼠抓取状态原样转发给外层——见 core/sessionview.h 里
    // SessionView::captureChanged 的注释，SessionWindow 只认这个公共信号，
    // 不需要知道内部真正持有抓取状态的是 m_view。
    connect(m_view, &RdpView::captureChanged, this, &RdpSession::captureChanged);

    m_toolbar = new FloatingToolbar(this);
    m_toolbar->setTitle(m_title);
    m_toolbar->attachTo(m_view);
    connect(m_toolbar, &FloatingToolbar::fullscreenToggleRequested, this, &RdpSession::toggleFullscreen);
    connect(m_toolbar, &FloatingToolbar::disconnectRequested, this, [this]() {
        m_client->disconnectFromHost();
        emit closeRequested();
    });

    connect(m_client, &RdpClient::connected, this, &RdpSession::handleConnected);
    connect(m_client, &RdpClient::disconnected, this, &RdpSession::handleDisconnected);
    connect(m_client, &RdpClient::errorOccurred, this, &RdpSession::handleError);
    connect(m_client, &RdpClient::frameChanged, m_view, &RdpView::setFrame);
    connect(m_client, &RdpClient::cursorShapeChanged, m_view, &RdpView::setCursorShape);
    connect(m_client, &RdpClient::cursorHidden, m_view, &RdpView::setCursorHidden);
    // 这一跳双方都在 GUI 线程，普通 connect() 就够，不用指定连接类型——
    // 真正的跨线程 BlockingQueuedConnection 是 worker 线程到 RdpClient
    // 那一跳(见 rdpclient.cpp)，到这里已经是同线程同步调用了。
    connect(m_client, &RdpClient::certificateVerificationRequested, this,
            &RdpSession::handleCertificateVerification);

    setState(ConnectionState::Connecting);

    if (!params.credentialRef.isEmpty() && m_credentials != nullptr) {
        // QPointer 守护：密钥链读取是异步 job，回调触发时这个 RdpSession
        // 完全可能已经被用户关掉 tab 销毁了，见 SpiceSession/VncSession
        // 里同一个模式的注释。
        QPointer<RdpSession> guard(this);
        m_credentials->load(params.credentialRef, [guard](bool ok, QString secret) {
            if (!guard)
                return;
            guard->startConnect(ok ? secret : QString());
        });
    } else {
        startConnect(QString());
    }
}

void RdpSession::startConnect(const QString &password)
{
    m_view->setErrorMessage(QString()); // 清掉上一次失败(如果有)留下的提示文字
    RdpClient::ConnectParams connectParams;
    connectParams.host = m_params.host;
    connectParams.port = m_params.port;
    connectParams.password = password;
    connectParams.proxy = m_params.proxy;
    connectParams.proxyPassword = m_params.proxyPassword;

    // 请求服务端按本机主屏幕的物理像素分辨率渲染桌面，而不是用一个固定的
    // 猜测值(之前写死 1280x800)——RdpView 的画面是"拉伸铺满整个 widget，
    // 不保持宽高比"(见 RemoteDisplayView::paintEvent() 的注释)，desktop
    // 尺寸跟本机分辨率差太多就会显得糊/变形，这也是用户反馈"分辨率不对"
    // 最直接的原因。乘 devicePixelRatio 是因为 QScreen::size() 返回的是
    // 逻辑像素(HiDPI 缩放前)，RDP 协议要的是物理像素数。
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QSize physicalSize = screen->size() * screen->devicePixelRatio();
        connectParams.desktopWidth = physicalSize.width();
        connectParams.desktopHeight = physicalSize.height();
    }

    // 支持"DOMAIN\用户名"写法——ConnectionProfile 目前没有单独的 domain
    // 字段(见 core/connectionprofile.h)，RDP 又天然需要账号信息，这是最
    // 小改动的做法：单个用户名输入框里按反斜杠拆一次，不带反斜杠就整个
    // 当用户名、domain 留空(交给服务端按本地账号处理)。
    const QString &username = m_params.username;
    const int sepIndex = username.indexOf(QLatin1Char('\\'));
    if (sepIndex >= 0) {
        connectParams.domain = username.left(sepIndex);
        connectParams.username = username.mid(sepIndex + 1);
    } else {
        connectParams.username = username;
    }

    m_client->connectToHost(connectParams);
}

void RdpSession::handleConnected(int width, int height)
{
    Q_UNUSED(width);
    Q_UNUSED(height);
    setState(ConnectionState::Connected);
    m_toolbar->setConnected(true);
}

void RdpSession::handleDisconnected()
{
    setState(ConnectionState::Closed);
    m_toolbar->setConnected(false);
}

void RdpSession::handleError(const QString &message)
{
    // Phase 5：见 SpiceSession::handleError() 的注释，同一套处理。
    setState(ConnectionState::Failed);
    m_view->setErrorMessage(message);
    qWarning() << "[rdpsession]" << message;
}

void RdpSession::toggleFullscreen()
{
    // 真正的全屏切换是 SessionWindow 统一做的，见 core/sessionview.h 里
    // fullscreenToggleRequested() 的注释，跟 SpiceSession/VncSession 完全
    // 一样的道理。
    emit fullscreenToggleRequested();
}

void RdpSession::setRenderingPaused(bool paused)
{
    if (m_view != nullptr)
        m_view->setRenderingPaused(paused);
}

void RdpSession::notifyFullscreenChanged()
{
    if (m_view != nullptr)
        m_view->handleWindowFullscreenChanged();
}

void RdpSession::releaseCapture()
{
    m_view->releaseCapture();
}

void RdpSession::disconnectSession()
{
    // 见 core/sessionview.h 里 disconnectSession() 的注释——跟 SpiceSession
    // 同一个模式：关 tab/关窗口之前主动断开一次，不指望析构函数兜底。
    m_client->disconnectFromHost();
}

void RdpSession::handleCertificateVerification(const QString &host, quint16 port, const QString &commonName,
                                                const QString &fingerprint, bool *outAccepted)
{
    Q_UNUSED(commonName);
    if (m_trustStore == nullptr) {
        *outAccepted = true; // 没有信任存储可查(理论上不会发生)，退回"接受"，不平白挡住连接
        return;
    }

    const QString protocolTag = SessionView::protocolCode(Protocol::Rdp);
    const QString trusted = m_trustStore->findTrustedFingerprint(host, port, protocolTag);

    if (trusted.isEmpty()) {
        // TOFU：第一次见到这个主机，直接信任、记下来，不打扰用户——交互
        // 规格原文是"指纹变化"才阻断，首次连接不用问。
        m_trustStore->trustFingerprint(host, port, protocolTag, fingerprint);
        *outAccepted = true;
        return;
    }
    if (trusted == fingerprint) {
        *outAccepted = true; // 没变，正常放行，不打扰用户
        return;
    }

    // 真正的"指纹变化"——阻断，在这弹确认。这个方法执行时已经身处 GUI
    // 线程(BlockingQueuedConnection 链路保证的，见 rdpworker.h 里
    // certificateVerificationRequested() 的注释)，可以安全地弹模态对话框。
    QMessageBox box(window());
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("主机指纹已变化"));
    box.setText(tr("“%1:%2”的证书指纹跟之前记录的不一样，可能是主机重装了系统，也可能存在中间人攻击。")
                    .arg(host)
                    .arg(port));
    box.setInformativeText(tr("旧指纹：%1\n新指纹：%2").arg(trusted, fingerprint));
    QPushButton *rejectButton = box.addButton(tr("拒绝"), QMessageBox::RejectRole);
    QPushButton *acceptButton = box.addButton(tr("接受并更新"), QMessageBox::AcceptRole);
    box.setDefaultButton(rejectButton);
    box.exec();

    bool accepted = false;
    if (box.clickedButton() == acceptButton) {
        // "接受需再次确认"——交互规格原文，这是有安全含义的操作，不能一次
        // 点击就生效。
        const auto confirm = QMessageBox::question(
            window(), tr("确认信任新指纹"),
            tr("确定要信任这个新指纹并继续连接吗？这次决定会被记录到本地审计日志。"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        accepted = (confirm == QMessageBox::Yes);
    }

    m_trustStore->logFingerprintDecision(host, port, protocolTag, trusted, fingerprint, accepted);
    if (accepted)
        m_trustStore->trustFingerprint(host, port, protocolTag, fingerprint);

    *outAccepted = accepted;
}

void RdpSession::setState(ConnectionState state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(m_state);
}
