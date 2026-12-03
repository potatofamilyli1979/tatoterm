#include "spice/spicesession.h"

#include <QDateTime>
#include <QDebug>
#include <QImage>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include "core/credentialstore.h"
#include "remotedisplay/floatingtoolbar.h"
#include "spice/sharedfolderdialog.h"
#include "spice/spiceclient.h"
#include "spice/spiceview.h"
#include "spice/usbredirectdialog.h"

SpiceSession::SpiceSession(const SpiceConnectParams &params, CredentialStore *credentials, QWidget *parent)
    : SessionView(parent), m_params(params), m_credentials(credentials)
{
    m_title = params.displayName.isEmpty() ? params.host : params.displayName;
    m_identity.protocol = SessionView::protocolCode(Protocol::Spice);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_client = new SpiceClient(this);
    m_view = new SpiceView(m_client, this);
    // 缩放模式、抓取模式这些从 QSettings 读——设置页改完对**新建的会话**生效
    // （已经开着的 tab 不动，跟终端那边"改字体要新开 tab"是同一个约定）。
    m_view->applyDisplaySettings();
    layout->addWidget(m_view);
    setFocusProxy(m_view);

    // 键鼠抓取状态原样转发给外层——见 core/sessionview.h 里
    // SessionView::captureChanged 的注释。
    connect(m_view, &SpiceView::captureChanged, this, &SpiceSession::captureChanged);

    m_toolbar = new FloatingToolbar(this);
    m_toolbar->setTitle(m_title);
    m_toolbar->attachTo(m_view);
    connect(m_toolbar, &FloatingToolbar::fullscreenToggleRequested, this, &SpiceSession::toggleFullscreen);
    // 只发关闭请求，**不在这里先断**：SessionWindow::closeSessionTab() 对还连着的
    // 会话会先弹确认，用户点"是"之后才调 disconnectSession() 断开。原来这里先
    // disconnectFromHost() 再发请求，确认框弹出来的时候连接已经断了，点"否"也
    // 回不去。
    connect(m_toolbar, &FloatingToolbar::disconnectRequested, this, &SessionView::closeRequested);

    auto *cadButton = m_toolbar->addAction(tr("Ctrl+Alt+Del"));
    cadButton->setToolTip(tr("发送 Ctrl+Alt+Del（快捷键 Ctrl+Alt+End）"));
    connect(cadButton, &QPushButton::clicked, m_view, &SpiceView::requestCtrlAltDelete);

    auto *usbButton = m_toolbar->addAction(tr("USB 重定向"));
    connect(usbButton, &QPushButton::clicked, this, [this]() {
        auto *dialog = new UsbRedirectDialog(m_client, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    auto *folderButton = m_toolbar->addAction(tr("目录映射"));
    connect(folderButton, &QPushButton::clicked, this, [this]() {
        auto *dialog = new SharedFolderDialog(m_client, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });

    // 会话内"已断开/连接失败"提示条上的两个按钮，见 RemoteDisplayView::showEndedBar()。
    connect(m_view, &RemoteDisplayView::reconnectRequested, this, &SessionView::reconnectRequested);
    connect(m_view, &RemoteDisplayView::closeRequested, this, &SessionView::closeRequested);

    connect(m_client, &SpiceClient::connected, this, &SpiceSession::handleConnected);
    connect(m_client, &SpiceClient::disconnected, this, &SpiceSession::handleDisconnected);
    connect(m_client, &SpiceClient::errorOccurred, this, &SpiceSession::handleError);
    connect(m_client, &SpiceClient::displayFrameChanged, m_view, &SpiceView::setFrame);
    // 远端画面尺寸——SPICE 没有 VNC/RDP 那种"connected(w,h)"的一次性结果，
    // 首帧的 QImage 尺寸就是 guest 当前分辨率；动态分辨率变化时会跟着更新。
    // 只在尺寸真的变了才发信号，不然每帧都刷一次界面。
    connect(m_client, &SpiceClient::displayFrameChanged, this, [this](const QImage &frame) {
        if (frame.width() <= 0 || frame.height() <= 0)
            return;
        if (m_identity.width == frame.width() && m_identity.height == frame.height())
            return;
        m_identity.width = frame.width();
        m_identity.height = frame.height();
        m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
        emit remoteIdentityChanged();
    });
    // guest agent 在不在——SPICE 唯一能拿到的"guest 里装了什么"的线索。
    connect(m_client, &SpiceClient::agentConnected, this, [this]() {
        m_identity.agentKnown = true;
        m_identity.agentConnected = true;
        m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
        emit remoteIdentityChanged();
    });
    connect(m_client, &SpiceClient::cursorShapeChanged, m_view, &SpiceView::setCursorShape);
    connect(m_client, &SpiceClient::cursorHidden, m_view, &SpiceView::setCursorHidden);
    connect(m_client, &SpiceClient::cursorPositionChanged, m_view, &SpiceView::setCursorPosition);
    connect(m_client, &SpiceClient::mouseModeChanged, m_view, &SpiceView::setRelativeMouseMode);
    // 分辨率同步补发：agent 真正就绪的那一刻用当前 SpiceView 尺寸主动补发
    // 一次、跳过 1 秒防抖——第一次 resizeEvent() 往往在 agent 握手完成前
    // 就已经发出去了，会被 spice-gtk 内部静默丢弃，不补发的话虚拟机会一直
    // 停留在上一次会话结束时的旧分辨率。
    connect(m_client, &SpiceClient::agentConnected, this, [this]() {
        // 同一个开关(见 spiceview.cpp resizeEvent() 的注释)——关掉之后连
        // 这次"agent 就绪补发一次"也跳过，不然开关等于只管了后续窗口
        // resize，agent 刚连上那一下还是会强制切一次分辨率。
        if (!QSettings().value(QStringLiteral("remoteDesktop/spiceDynamicResolution"), true).toBool())
            return;
        m_client->updateDisplayResolution(m_view->width() & ~1, m_view->height() & ~1);
        m_client->flushDisplayResolution();
    });

    setState(ConnectionState::Connecting);

    if (!params.credentialRef.isEmpty() && m_credentials != nullptr) {
        // QPointer 守护：密钥链读取是异步 job，回调触发时这个 SpiceSession
        // 完全可能已经被用户关掉 tab 销毁了(比如手滑点错又立刻关掉)，不能
        // 直接在 lambda 里裸存 this。
        QPointer<SpiceSession> guard(this);
        m_credentials->load(params.credentialRef, [guard](bool ok, QString secret) {
            if (!guard)
                return;
            guard->startConnect(ok ? secret : QString());
        });
    } else {
        startConnect(QString());
    }
}

void SpiceSession::startConnect(const QString &password)
{
    m_view->hideEndedBar(); // 清掉上一次失败(如果有)留下的提示条
    SpiceClient::ConnectParams connectParams;
    connectParams.host = m_params.host;
    connectParams.port = m_params.port;
    connectParams.tlsPort = m_params.tlsPort;
    connectParams.password = password;
    connectParams.proxy = m_params.proxy;
    connectParams.proxyPassword = m_params.proxyPassword;
    m_client->connectToHost(connectParams);
}

void SpiceSession::handleConnected()
{
    // 会话连上就说明"agent 状态可判断"了——没装 agent 的话它永远不会来，
    // 界面显示"未连接"是准确的（不是"还不知道"）。
    m_identity.agentKnown = true;
    m_identity.observedAt = QDateTime::currentSecsSinceEpoch();
    emit remoteIdentityChanged();
    setState(ConnectionState::Connected);
    m_toolbar->setConnected(true);
}

void SpiceSession::handleDisconnected()
{
    m_toolbar->setConnected(false);
    // 已经是 Failed(先报了错)就保持：不能被随后这次断开改写成"已退出"，提示条
    // 上也要留着失败原因。VNC/RDP 的 worker 失败时都是先 errorOccurred 再
    // disconnected；SPICE 目前实测是二选一，同样处理，免得以后顺序变了又踩。
    if (m_state == ConnectionState::Failed)
        return;
    setState(ConnectionState::Closed);
    m_view->showEndedBar(tr("连接已断开"));
}

void SpiceSession::handleError(const QString &message)
{
    // Phase 5：黑屏上叠一行失败原因 + tab 状态文字，不再是"只有日志能看到
    // 出错、界面上跟卡住没区别"。重试/编辑连接这两个动作先不做——已有的
    // 路径(在连接管理器里双击同一条 profile 重新发起、或编辑它)已经够用，
    // 不重复造一遍。
    setState(ConnectionState::Failed);
    m_toolbar->setConnected(false);
    m_view->showEndedBar(message);
    qWarning() << "[spicesession]" << message;
}

void SpiceSession::toggleFullscreen()
{
    // 真正的全屏切换(隐藏 TopBar/tab 条、锁住 tab 切换快捷键)是
    // SessionWindow 统一做的——它是唯一知道自己是顶层窗口、也是唯一持有
    // TopBar/ShortcutRouter 的对象，SpiceSession 只管转发这个请求，不直接
    // 调 window()->showFullScreen()。
    emit fullscreenToggleRequested();
}

void SpiceSession::setRenderingPaused(bool paused)
{
    if (m_view != nullptr)
        m_view->setRenderingPaused(paused);
}

void SpiceSession::notifyFullscreenChanged()
{
    if (m_view != nullptr)
        m_view->handleWindowFullscreenChanged();
}

void SpiceSession::releaseCapture()
{
    m_view->releaseCapture();
}

void SpiceSession::disconnectSession()
{
    // 见 core/sessionview.h 里 disconnectSession() 的注释——关 tab/关窗口
    // 之前必须先调用这个，不能指望 SpiceClient 析构函数里那次自动触发的
    // disconnectFromHost() 兜底，那条路径实测会崩。
    m_client->disconnectFromHost();
}

void SpiceSession::setState(ConnectionState state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(m_state);
}
