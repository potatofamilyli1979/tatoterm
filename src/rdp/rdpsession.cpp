#include "rdp/rdpsession.h"

#include <QButtonGroup>
#include <QDebug>
#include <QDateTime>
#include <QEvent>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include "core/credentialstore.h"
#include "core/truststore.h"
#include "rdp/rdpclient.h"
#include "rdp/rdpdesktopsize.h"
#include "rdp/rdpview.h"
#include "remotedisplay/floatingtoolbar.h"

RdpSession::RdpSession(const RdpConnectParams &params, CredentialStore *credentials, TrustStore *trustStore,
                       QWidget *parent)
    : SessionView(parent), m_params(params), m_credentials(credentials), m_trustStore(trustStore)
{
    m_title = params.displayName.isEmpty() ? params.host : params.displayName;
    m_identity.protocol = SessionView::protocolCode(Protocol::Rdp);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_client = new RdpClient(this);
    m_view = new RdpView(m_client, this);
    // 缩放模式、抓取模式这些从 QSettings 读——设置页改完对**新建的会话**生效
    // （已经开着的 tab 不动，跟终端那边"改字体要新开 tab"是同一个约定）。
    m_view->applyDisplaySettings();
    layout->addWidget(m_view);
    // 显示区域第一次拿到正常尺寸时再连：初始分辨率取它，而不是整块屏幕。
    m_view->installEventFilter(this);
    connect(m_view, &RdpView::viewportResized, this, [this]() {
        maybeStartInitialConnect();
        scheduleFullscreenResolution();
    });

    // 窗口缩放/全屏/换屏后的合并计时器。Win7 等不支持动态分辨率的服务端
    // 只能重连来应用新尺寸，所以重连另外用一个更长的计时器：等窗口尺寸
    // 稳定（用户拖完窗口）之后再断一次，避免拖动过程中反复断连。
    m_resolutionTimer = new QTimer(this);
    m_resolutionTimer->setSingleShot(true);
    m_resolutionTimer->setInterval(100);
    connect(m_resolutionTimer, &QTimer::timeout, this, &RdpSession::applyDesktopResolution);

    // 显示区域一直没出来的兜底（某些嵌入/后台标签页场景）：别让会话永远
    // 停在"连接中"，到点就按屏幕尺寸先连上。
    m_connectDelayTimer = new QTimer(this);
    m_connectDelayTimer->setSingleShot(true);
    m_connectDelayTimer->setInterval(500);
    connect(m_connectDelayTimer, &QTimer::timeout, this, [this]() {
        if (m_initialConnectStarted || !m_passwordReady)
            return;
        m_initialConnectStarted = true;
        startConnect(m_sessionPassword);
    });

    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    m_reconnectTimer->setInterval(800);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
        const QSize target = m_pendingReconnectSize;
        m_pendingReconnectSize = QSize();
        if (target.isEmpty() || m_state != ConnectionState::Connected || m_reconnecting)
            return;
        if (target == m_lastDesktopSize)
            return;
        reconnectWithDesktopSize(target);
    });

    setFocusProxy(m_view);

    // 键鼠抓取状态原样转发给外层——见 core/sessionview.h 里
    // SessionView::captureChanged 的注释，SessionWindow 只认这个公共信号，
    // 不需要知道内部真正持有抓取状态的是 m_view。
    connect(m_view, &RdpView::captureChanged, this, &RdpSession::captureChanged);

    m_toolbar = new FloatingToolbar(this);
    m_toolbar->setTitle(m_title);
    m_toolbar->attachTo(m_view);
    connect(m_toolbar, &FloatingToolbar::fullscreenToggleRequested, this, &RdpSession::toggleFullscreen);
    // 只发关闭请求，确认之后由 SessionWindow 断开，见 SpiceSession 构造函数里的注释。
    connect(m_toolbar, &FloatingToolbar::disconnectRequested, this, &SessionView::closeRequested);

    // 见 RemoteDisplayView::requestCtrlAltDelete() 的注释。
    auto *cadButton = m_toolbar->addAction(tr("Ctrl+Alt+Del"));
    cadButton->setToolTip(tr("发送 Ctrl+Alt+Del（快捷键 Ctrl+Alt+End）"));
    connect(cadButton, &QPushButton::clicked, m_view, &RdpView::requestCtrlAltDelete);

    // Wayland 下读不到其他应用的剪贴板、或老服务端不请求本机剪贴板时，
    // 用户点这个按钮，把本机文本作为 Unicode 键盘输入直接打进远端。
    // 画面缩放：原始比例（保持宽高比，留黑边）vs 拉伸（铺满窗口，可能
    // 变形）。设置页的「默认缩放」仍然决定新会话初始值；工具栏改动会同时
    // 写回默认值，下次开会话沿用用户上次的选择。
    auto *fitButton = m_toolbar->addAction(tr("原始比例"));
    fitButton->setCheckable(true);
    fitButton->setToolTip(tr("按远端原始宽高比缩放，剩余区域留黑边"));
    auto *stretchButton = m_toolbar->addAction(tr("拉伸"));
    stretchButton->setCheckable(true);
    stretchButton->setToolTip(tr("拉伸铺满窗口（宽高比不一致时会变形）"));
    auto *scaleGroup = new QButtonGroup(this);
    scaleGroup->setExclusive(true);
    scaleGroup->addButton(fitButton, 0);
    scaleGroup->addButton(stretchButton, 1);
    const auto syncScaleButtons = [fitButton, stretchButton](RemoteDisplayView::ScaleMode mode) {
        fitButton->setChecked(mode == RemoteDisplayView::ScaleMode::KeepAspect);
        stretchButton->setChecked(mode == RemoteDisplayView::ScaleMode::Stretch);
    };
    syncScaleButtons(m_view->scaleMode());
    connect(m_view, &RemoteDisplayView::scaleModeChanged, this, syncScaleButtons);
    connect(scaleGroup, &QButtonGroup::idClicked, this, [this](int id) {
        const auto mode = id == 0 ? RemoteDisplayView::ScaleMode::KeepAspect
                                  : RemoteDisplayView::ScaleMode::Stretch;
        m_view->setScaleMode(mode);
        QSettings().setValue(QStringLiteral("remoteDesktop/scaleMode"),
                             mode == RemoteDisplayView::ScaleMode::KeepAspect
                                 ? QStringLiteral("keepAspect")
                                 : QStringLiteral("stretch"));
    });

    auto *pasteButton = m_toolbar->addAction(tr("粘贴本机文本"));
    pasteButton->setToolTip(tr("把本机剪贴板文本作为键盘输入发送到远端（Wayland 下用这个）"));
    connect(pasteButton, &QPushButton::clicked, m_client, &RdpClient::sendLocalClipboardText);

    // 会话内"已断开/连接失败"提示条上的两个按钮，见 RemoteDisplayView::showEndedBar()。
    connect(m_view, &RemoteDisplayView::reconnectRequested, this, &SessionView::reconnectRequested);
    connect(m_view, &RemoteDisplayView::closeRequested, this, &SessionView::closeRequested);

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
            guard->m_sessionPassword = ok ? secret : QString();
            guard->m_passwordReady = true;
            guard->maybeStartInitialConnect();
        });
    } else {
        m_sessionPassword = QString();
        m_passwordReady = true;
        maybeStartInitialConnect();
    }
}

bool RdpSession::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view && event != nullptr && event->type() == QEvent::Show) {
        // Show 事件发出时子控件可能还没完成显示，推迟到下一轮事件循环再读
        // 尺寸；viewportResized 那条路也会触发同一个判断。
        QTimer::singleShot(0, this, &RdpSession::maybeStartInitialConnect);
    }
    return SessionView::eventFilter(watched, event);
}

void RdpSession::maybeStartInitialConnect()
{
    if (m_initialConnectStarted || !m_passwordReady || m_view == nullptr)
        return;
    // 显示区域有正常尺寸才连（小于 200 宽高按还没布局好处理，RDP 也要求
    // 最小 200）；首次连接用它的尺寸，而不是整块屏幕。
    const bool viewReady = m_view->isVisible() && m_view->width() >= 200
                           && m_view->height() >= 200;
    if (!viewReady) {
        if (m_connectDelayTimer != nullptr && !m_connectDelayTimer->isActive())
            m_connectDelayTimer->start();
        return;
    }
    m_initialConnectStarted = true;
    if (m_connectDelayTimer != nullptr)
        m_connectDelayTimer->stop();
    startConnect(m_sessionPassword);
}

void RdpSession::startConnect(const QString &password, const QSize &desktopSizeOverride)
{
    m_view->hideEndedBar(); // 清掉上一次失败(如果有)留下的提示条
    m_sessionPassword = password;
    m_pendingReconnectSize = QSize();
    if (m_reconnectTimer != nullptr)
        m_reconnectTimer->stop();
    RdpClient::ConnectParams connectParams;
    connectParams.host = m_params.host;
    connectParams.port = m_params.port;
    connectParams.password = password;
    connectParams.proxy = m_params.proxy;
    connectParams.proxyPassword = m_params.proxyPassword;

    // 请求服务端按哪个尺寸渲染桌面——**这一项决定了远程文字看起来多大**，
    // 详细取舍见 rdp/rdpdesktopsize.h。
    //
    // 初始尺寸取 **RDP 显示区域（m_view）**：窗口模式下就是窗口内的画面区域，
    // 全屏时自然等于屏幕尺寸。以前初始取整块屏幕（还是 primaryScreen()，
    // 扩展屏上会发错屏），窗口模式下远端就比显示区域大，画面被缩小。调用方
    // 会等显示区域布局完成后再发起首次连接；取不到时才退回会话窗口所在屏幕
    // （currentScreen()，不是主屏）。
    //
    // 注：能让服务端自己按 DPI 缩放的 DesktopScaleFactor/DeviceScaleFactor 是
    // Win8.1/Server 2012 R2 起才有的能力，Win7 服务端不认；连上之后动态改
    // 分辨率（Display Control 通道）同样要 Win8+。所以对 Win7 目标，只能靠
    // "请求小一点 + 本机放大"这一条路，窗口缩放/全屏时再靠重连换尺寸。
    QScreen *screen = currentScreen();
    const bool viewReady = m_view != nullptr && m_view->isVisible()
                           && m_view->width() >= 200 && m_view->height() >= 200;
    QSize baseLogical(1280, 800);
    qreal devicePixelRatio = 1.0;
    if (viewReady) {
        baseLogical = m_view->size();
        devicePixelRatio = m_view->devicePixelRatioF();
    } else if (screen != nullptr) {
        // QScreen::size() 是**逻辑**像素（HiDPI 缩放前），正是这里要的那个值。
        baseLogical = screen->size();
        devicePixelRatio = screen->devicePixelRatio();
    }
    const QString resolutionMode =
        QSettings().value(QLatin1String(rdpdesktopsize::kSettingsKey),
                          QLatin1String(rdpdesktopsize::kModeFollowLogical))
            .toString();
    QSize desktopSize = desktopSizeOverride;
    if (!desktopSize.isValid() || desktopSize.isEmpty())
        desktopSize = rdpdesktopsize::requestedSize(resolutionMode, baseLogical, devicePixelRatio);
    connectParams.desktopWidth = desktopSize.width();
    connectParams.desktopHeight = desktopSize.height();
    m_lastDesktopSize = desktopSize;
    qInfo() << "[rdpsession] 初始桌面尺寸" << desktopSize
            << "source=" << (viewReady ? QStringLiteral("view") : QStringLiteral("screen"))
            << "screen=" << (screen != nullptr ? screen->name() : QStringLiteral("<none>"))
            << "base=" << baseLogical << "dpr=" << devicePixelRatio
            << "mode=" << resolutionMode
            << (desktopSizeOverride.isValid() ? QStringLiteral("（自动重连覆盖）")
                                              : QString());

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
    m_reconnecting = false;
    m_pendingReconnectSize = QSize();
    // 会话窗口换屏时（拖到扩展屏/主屏）也要重新算目标尺寸。窗口 handle 在
    // 这里一定已经建好；每次重连只连一次。
    if (!m_screenChangeConnected) {
        if (QWidget *topLevel = window(); topLevel != nullptr) {
            if (QWindow *handle = topLevel->windowHandle(); handle != nullptr) {
                connect(handle, &QWindow::screenChanged, this,
                        &RdpSession::scheduleFullscreenResolution);
                m_screenChangeConnected = true;
            }
        }
    }
    // 分辨率是握手之后唯一稳定拿得到的"远端信息"。
    m_identity.width = width;
    m_identity.height = height;
    m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
    emit remoteIdentityChanged();
    setState(ConnectionState::Connected);
    m_toolbar->setConnected(true);
    qInfo() << "[rdpsession] RDP 已连接：远端桌面" << width << "x" << height;
    // 连上后再核对一次：连接期间窗口尺寸可能变了；Win8.1+ 下「跟随本机」
    // 还要把初始的逻辑尺寸升级成"物理像素 + DPI 缩放"。目标没变时
    // applyDesktopResolution() 会直接返回，不会反复重连。
    scheduleFullscreenResolution();
}

void RdpSession::handleDisconnected()
{
    // 主动重连时旧 worker 退出也会发 disconnected，这是预期行为，不能弹
    // "连接已断开"提示条。
    if (m_reconnecting)
        return;
    m_toolbar->setConnected(false);
    // 连接失败时 RdpWorker 是先 errorOccurred 再 disconnected：已经是 Failed 就
    // 保持，见 SpiceSession::handleDisconnected() 的注释。
    if (m_state == ConnectionState::Failed)
        return;
    setState(ConnectionState::Closed);
    m_view->showEndedBar(tr("连接已断开"));
}

void RdpSession::handleError(const QString &message)
{
    m_reconnecting = false;
    m_pendingReconnectSize = QSize();
    // Phase 5：见 SpiceSession::handleError() 的注释，同一套处理。
    setState(ConnectionState::Failed);
    m_toolbar->setConnected(false);
    m_view->showEndedBar(message);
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
    // 等窗口管理器完成全屏尺寸调整后再读 view 的物理尺寸。
    scheduleFullscreenResolution();
}

void RdpSession::scheduleFullscreenResolution()
{
    // 合并连续的 resize/全屏事件，等窗口几何稳定后再算一次。
    if (m_resolutionTimer != nullptr)
        m_resolutionTimer->start();
}

QScreen *RdpSession::currentScreen() const
{
    if (m_view != nullptr) {
        // 会话窗口（标签页所在的那个顶层窗口）当前所在的屏幕。**不能退回
        // primaryScreen()**：窗口在扩展屏上时那样会一直发送主屏尺寸。
        if (QWidget *topLevel = m_view->window(); topLevel != nullptr) {
            if (QScreen *screen = topLevel->screen(); screen != nullptr)
                return screen;
        }
        if (QScreen *screen = m_view->screen(); screen != nullptr)
            return screen;
    }
    return QGuiApplication::primaryScreen();
}

void RdpSession::applyDesktopResolution()
{
    if (m_client == nullptr || m_view == nullptr)
        return;
    // 连接/重连过程中不要发（channel 还没建好，重连时也避免自我循环）。
    if (m_state != ConnectionState::Connected || m_reconnecting)
        return;
    // 后台标签页不跟随主窗口尺寸，切回来后再由 resize 事件补上。
    if (!m_view->isVisible() || m_view->width() <= 0 || m_view->height() <= 0)
        return;
    const QString mode = QSettings().value(
        QLatin1String(rdpdesktopsize::kSettingsKey),
        QLatin1String(rdpdesktopsize::kModeFollowLogical)).toString();
    const qreal dpr = m_view->devicePixelRatioF();
    const rdpdesktopsize::DynamicRequest request =
        rdpdesktopsize::dynamicRequest(mode, m_view->size(), dpr,
                                       m_client->displayControlAvailable());
    if (!request.valid || request.size.isEmpty())
        return; // 固定尺寸模式：尊重静态选择

    if (request.needsReconnect) {
        if (request.size == m_lastDesktopSize)
            return;
        // Win7/2008 R2 等没有 Display Control 通道，改不了正在运行的桌面
        // 分辨率；只能等窗口尺寸稳定后断开重连，把新尺寸当初始尺寸带过去
        // （效果等同于 sdl-freerdp /f 在连接时按屏幕尺寸建会话）。
        m_pendingReconnectSize = request.size;
        if (m_reconnectTimer != nullptr)
            m_reconnectTimer->start(); // 重新计时：还在拖窗口就继续等
        return;
    }

    if (request.size == m_lastDesktopSize)
        return;
    m_lastDesktopSize = request.size;
    qInfo() << "[rdpsession] 请求远端桌面尺寸" << request.size << "scale"
            << request.scaleFactor << "screen="
            << (currentScreen() != nullptr ? currentScreen()->name() : QStringLiteral("<none>"));
    m_client->requestDesktopSize(request.size.width(), request.size.height(),
                                 request.scaleFactor);
}

void RdpSession::reconnectWithDesktopSize(const QSize &size)
{
    if (m_reconnecting || m_client == nullptr || size.isEmpty())
        return;
    if (m_state != ConnectionState::Connected)
        return;
    m_reconnecting = true;
    m_pendingReconnectSize = QSize();
    qInfo() << "[rdpsession] 服务端不支持动态分辨率，重新连接以应用桌面尺寸" << size;
    setState(ConnectionState::Connecting);
    m_toolbar->setConnected(false);
    // startConnect 里 m_client->connectToHost() 会先断开旧 worker；旧 worker
    // 的 disconnected 会被 m_reconnecting 挡住，不提示"连接已断开"。
    startConnect(m_sessionPassword, size);
}

void RdpSession::releaseCapture()
{
    m_view->releaseCapture();
}

void RdpSession::disconnectSession()
{
    // 见 core/sessionview.h 里 disconnectSession() 的注释——跟 SpiceSession
    // 同一个模式：关 tab/关窗口之前主动断开一次，不指望析构函数兜底。
    if (m_resolutionTimer != nullptr)
        m_resolutionTimer->stop();
    if (m_reconnectTimer != nullptr)
        m_reconnectTimer->stop();
    m_pendingReconnectSize = QSize();
    m_client->disconnectFromHost();
}

void RdpSession::handleCertificateVerification(const QString &host, quint16 port, const QString &commonName,
                                                const QString &fingerprint, bool *outAccepted)
{
    // 证书 CN 是 RDP 能拿到的唯一"这机器是谁"的线索（通常是主机名或
    // 域成员名）。它不可信（自签证书可以随便写），只用于展示。
    if (!commonName.isEmpty() && m_identity.certCommonName != commonName) {
        m_identity.certCommonName = commonName;
        m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
        emit remoteIdentityChanged();
    }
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
