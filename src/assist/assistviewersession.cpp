#include "assist/assistviewersession.h"

#include <QJsonArray>
#include <QTimer>

#include "assist/assistapi.h"
#include "assist/assistclient.h"
#include "assist/assistprotocol.h"
#include "core/connectionstate.h"
#include "core/syncclient.h"
#include "terminal/experimental/termwidget.h"

namespace
{
// "你敲的键没生效"这句临时提示挂多久。够看清，又不至于一直挂着让人以为卡住了。
constexpr int kHintMs = 3000;
} // namespace

AssistViewerSession::AssistViewerSession(SyncClient *sync, const Info &info, QWidget *parent)
    : TerminalSessionBase(nullptr, parent), m_sync(sync), m_info(info)
{
    m_scope = info.scope.isEmpty() ? QStringLiteral("view") : info.scope;
    m_holder = info.holder.isEmpty() ? QStringLiteral("owner") : info.holder;

    // 连接彻底断开（重连也放弃）之后不自动摘掉 tab：那条"已结束 + 原因"的提示
    // 得让用户看清（跟 SSH 会话同一个理由，见 setAutoCloseTabOnFinish()）。
    setAutoCloseTabOnFinish(false);

    m_api = new AssistApi(sync, this);
    m_client = new AssistClient(this);
    // 会话凭据每次现取：重连要换一个新的（服务端那边的短时 token 一结束就
    // 作废，用旧的只会一直失败）。跟 AssistHost 是同一条路径。
    m_client->setTokenFetcher([this](std::function<void(const QString &)> onToken,
                                      std::function<void(const QString &)> onError) {
        if (m_info.sessionId.isEmpty()) {
            onError(tr("协助会话已结束"));
            return;
        }
        m_api->fetchSessionToken(
            m_info.sessionId,
            [onToken, onError](bool ok, const QJsonObject &payload, const QString &error) {
                if (!ok) {
                    onError(error);
                    return;
                }
                const QString token = payload.value(QStringLiteral("ws_token")).toString();
                if (token.isEmpty()) {
                    onError(tr("服务端没有返回协助凭据"));
                    return;
                }
                onToken(token);
            });
    });

    startExternalStream(info.ownerName.isEmpty() ? tr("远程协助") : tr("协助 · %1").arg(info.ownerName));

    // 协助方自己的输入。**门控放在这一层，跟主人侧故意不一样**：主人侧本地终端
    // 的键鼠是直接写进 pty 的（不经过任何信号），只在信号层拦是拦不住的，所以
    // 那边必须门控在 TermWidget 内部；协助方这一端永远是外部字节流模式，所有
    // 输入都从 outgoingData() 出来，在这里丢弃就是完整的。
    connect(termWidget(), &TermWidget::outgoingData, this, &AssistViewerSession::onLocalInput);
    // resizeRequested 故意不接：网格是主人的（meta 里给的），协助方窗口大小变化
    // 不该反过来改主人的 pty 尺寸——那样主人那屏会被改成协助方窗口的形状。

    m_hintTimer = new QTimer(this);
    m_hintTimer->setSingleShot(true);
    connect(m_hintTimer, &QTimer::timeout, this, [this]() {
        m_transientHint.clear();
        buildStatusText();
    });

    connect(m_client, &AssistClient::connectedOk, this, [this](const QJsonObject &hello) {
        setState(ConnectionState::Connected);
        // 对端在不在线由服务端直接回答（both_online），不靠"我先假定在线"——
        // 协助方先在线的场景很常见（主人还没连上来）。
        const bool bothOnline = hello.value(QStringLiteral("both_online")).toBool();
        if (bothOnline != m_peerOnline) {
            m_peerOnline = bothOnline;
            emit peerOnlineChanged(bothOnline);
        }
        applyScopeState(hello.value(QStringLiteral("scope")).toString(m_scope),
                        hello.value(QStringLiteral("holder")).toString(m_holder), true);
    });
    connect(m_client, &AssistClient::controlMessage, this, &AssistViewerSession::handleControlMessage);
    connect(m_client, &AssistClient::binaryMessage, this, &AssistViewerSession::handleBinary);
    connect(m_client, &AssistClient::stopped, this, [this](const QString &reason) {
        if (m_active)
            shutdown(reason);
    });
    connect(m_client, &AssistClient::errorOccurred, this, [this](const QString &message) {
        // 连接期/重连期的错误是过程性的（AssistClient 自己在退避重试），值得让
        // 用户看到但不该结束会话；状态栏那句临时提示就是给这个用的。
        m_transientHint = message;
        buildStatusText();
        m_hintTimer->start(kHintMs);
    });

    // 基类"会话已结束"提示条上的「重连」按钮发的是 SessionView::reconnectRequested；
    // SessionWindow 收到它会拿 profile 重建会话——协助会话没有 profile，那边是
    // 空操作，所以这里自己接住：重连就是重新取一次凭据、重新连上数据口。
    connect(this, &SessionView::reconnectRequested, this, [this]() {
        if (m_active)
            return;
        m_active = true;
        m_stopped = false;
        resetEndedBar();
        m_client->start(AssistClient::Mode::Session);
    });

    m_active = true;
    buildStatusText();
    m_client->start(AssistClient::Mode::Session);
}

AssistViewerSession::~AssistViewerSession()
{
    // 析构里不调 disconnectSession()：那个会发 REST 请求（end），而这个对象
    // 正在析构、它的子对象（AssistApi/SyncClient 回调）随时可能没了。关 tab 的
    // 路径上 SessionWindow 会**先**调 disconnectSession()，那才是发结束请求的
    // 地方（见 core/sessionview.h 里那段"必须主动断开"的说明）。
    m_active = false;
    m_client->stop();
}

void AssistViewerSession::disconnectSession()
{
    if (m_info.sessionId.isEmpty())
        return;
    // 任一端结束都算结束：协助方关掉这个 tab 就该让主人那边立刻收到"协助已
    // 结束"，否则主人的界面上会一直挂着"正在被 X 协助"。
    const QString sessionId = m_info.sessionId;
    m_api->end(sessionId, QStringLiteral("helper_ended"),
               [](bool, const QJsonObject &, const QString &) {});
    m_active = false;
    m_stopped = true;
    m_client->stop();
}

void AssistViewerSession::onLocalInput(const QByteArray &data)
{
    if (data.isEmpty() || m_stopped)
        return;
    // scope=view 时控制权必然在主人手里（服务端降 scope 会连带收回控制权），
    // 所以这里只看 holder 一个条件就够，不用再看 scope。
    if (m_holder != QLatin1String("helper")) {
        // 不发给服务端（服务端也会驳回，发了只是白占带宽+留一条 abuse 审计），
        // 但要给一句提示：键盘"没反应"必须能解释，不能让人以为程序卡了。
        m_transientHint = m_scope == QLatin1String("view")
                              ? tr("当前只读 · 请让主人开放操作权限")
                              : tr("控制权在主人手里 · 请让主人移交控制权");
        buildStatusText();
        m_hintTimer->start(kHintMs);
        emit inputIgnored();
        return;
    }
    QString error;
    if (!m_client->sendTerminalData(assistproto::BinaryType::TerminalInput, data, &error)) {
        // 终端字节不能丢（设计 §6.3）：发不出去就是发不出去，说清楚，别装作
        // 输入成功了。
        m_transientHint = error;
        buildStatusText();
        m_hintTimer->start(kHintMs);
    }
}

void AssistViewerSession::handleBinary(int type, quint32 /*seq*/, const QByteArray &payload)
{
    // 协助方只会收到主人的输出。Frame（画面帧）是 P2 远程桌面那一路的，
    // 终端会话不该收到；真收到了也是忽略，不是错误。
    if (type != int(assistproto::BinaryType::TerminalOutput))
        return;
    termWidget()->feedIncoming(payload);
}

void AssistViewerSession::handleControlMessage(const QJsonObject &message)
{
    const QString kind = message.value(QStringLiteral("t")).toString();

    if (kind == QLatin1String(assistproto::msg::kPresence)) {
        const bool online = message.value(QStringLiteral("both_online")).toBool()
                            || message.value(QStringLiteral("online")).toBool();
        if (online != m_peerOnline) {
            m_peerOnline = online;
            emit peerOnlineChanged(online);
            buildStatusText();
        }
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kMeta)) {
        // 网格：主人给多少就渲染多少，两端同一屏（见 TermWidget::setFixedGrid()）。
        const int cols = message.value(QStringLiteral("cols")).toInt();
        const int rows = message.value(QStringLiteral("rows")).toInt();
        if (cols > 0 && rows > 0) {
            termWidget()->setFixedGrid(cols, rows);
            m_sawMeta = true;
        }
        const QJsonArray labels = message.value(QStringLiteral("labels")).toArray();
        m_info.targetLabels.clear();
        for (const QJsonValue &value : labels)
            m_info.targetLabels << value.toString();
        buildStatusText();
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kScope)) {
        applyScopeState(message.value(QStringLiteral("scope")).toString(m_scope),
                        message.value(QStringLiteral("holder")).toString(m_holder), true);
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kControl)) {
        applyScopeState(m_scope, message.value(QStringLiteral("holder")).toString(m_holder), true);
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kInputRejected)) {
        // 正常情况下到不了这里（本地已经按控制权拦过一道了），能到就说明服务端
        // 的状态比我们新——把本地状态按"控制权不在我"处理，并如实提示。
        m_holder = QStringLiteral("owner");
        emit controlChanged(m_holder);
        m_transientHint = tr("输入被服务端驳回 · 控制权不在你手里");
        buildStatusText();
        m_hintTimer->start(kHintMs);
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kBye)) {
        shutdown(assistproto::endReasonText(message.value(QStringLiteral("reason")).toString()));
        return;
    }
}

void AssistViewerSession::applyScopeState(const QString &scope, const QString &holder, bool notify)
{
    const bool scopeChangedNow = !scope.isEmpty() && scope != m_scope;
    const bool holderChangedNow = !holder.isEmpty() && holder != m_holder;
    if (!scope.isEmpty())
        m_scope = scope;
    if (!holder.isEmpty())
        m_holder = holder;
    // 权限/控制权一变，之前那句"你没有控制权，请让主人移交"就过期了——主人
    // 刚把它改成只读，还挂着"请让主人移交控制权"是在说反话。当场收掉，让状态
    // 栏立刻显示新的真实状态。（端到端测试撞出来的：降级成只读之后那 3 秒里
    // 状态栏显示的仍是上一句提示。）
    if (scopeChangedNow || holderChangedNow) {
        m_transientHint.clear();
        if (m_hintTimer != nullptr)
            m_hintTimer->stop();
    }
    buildStatusText();
    if (notify && scopeChangedNow)
        emit scopeChanged(m_scope);
    if (notify && holderChangedNow)
        emit controlChanged(m_holder);
}

void AssistViewerSession::buildStatusText()
{
    QString text;
    if (!m_transientHint.isEmpty()) {
        text = m_transientHint;
    } else if (!m_peerOnline) {
        text = tr("等待主人连上来");
    } else if (m_holder == QLatin1String("helper")) {
        text = tr("可操作 · 控制权在你");
    } else if (m_scope == QLatin1String("view")) {
        text = tr("只读");
    } else {
        text = tr("可操作 · 控制权在主人");
    }
    if (!m_info.targetLabels.isEmpty())
        text += tr(" · %1").arg(m_info.targetLabels.join(QStringLiteral(", ")));
    if (m_info.recording)
        text += tr(" · 正在录制");
    if (text == m_statusText)
        return;
    m_statusText = text;
    emit extraStatusChanged(m_statusText);
}

void AssistViewerSession::shutdown(const QString &reason)
{
    if (!m_active)
        return;
    m_active = false;
    m_stopped = true;
    m_client->stop();
    setState(ConnectionState::Closed);
    // 画面停在最后一屏，浮出"协助已结束 + 原因"那条提示。不显示「重连」按钮：
    // 会话已经结束了，重连只会重新取一次凭据再被拒一次（服务端不再签发），
    // 留着那个按钮就是骗人。真要再协助一次，得主人重新发邀请。
    setEndedBar(tr("协助已结束：%1").arg(reason), false);
    notifySessionFinished();
}
