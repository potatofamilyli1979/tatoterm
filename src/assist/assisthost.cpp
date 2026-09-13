#include "assist/assisthost.h"

#include <QJsonArray>
#include <QJsonObject>

#include "assist/assistapi.h"
#include "assist/assistclient.h"
#include "assist/assistprotocol.h"
#include "core/syncclient.h"
#include "terminal/experimental/termwidget.h"

AssistHost::AssistHost(SyncClient *sync, QObject *parent) : QObject(parent), m_sync(sync)
{
    m_api = new AssistApi(sync, this);
    m_client = new AssistClient(this);
    // 会话口的凭据是短时 token，重连时必须重新换一个（不能用旧的：服务端那边
    // 虽然允许一定时长的重放，但会话一结束就全部作废，重新换最省心）。
    m_client->setTokenFetcher([this](std::function<void(const QString &)> onToken,
                                      std::function<void(const QString &)> onError) {
        if (m_sessionId.isEmpty()) {
            onError(tr("协助会话已结束"));
            return;
        }
        m_api->fetchSessionToken(m_sessionId, [onToken, onError](bool ok, const QJsonObject &payload,
                                                                  const QString &error) {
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

    connect(m_client, &AssistClient::connectedOk, this, [this](const QJsonObject &hello) {
        m_peerOnline = false; // 等对端的 presence 才算真的对上
        m_scope = hello.value(QStringLiteral("scope")).toString(m_scope);
        m_holder = hello.value(QStringLiteral("holder")).toString(m_holder);
        emit scopeChanged(m_scope);
        emit controlChanged(m_holder);
        applyInputGate();
        // 网格尺寸 + 一屏快照：对方可能比我们晚连上来（他的 WS 还没进组时
        // 我们发的消息服务端不会转给任何人），所以这两件事在"自己连上"和
        // "对端上线"两处都要做一遍（见 sendInitialState()）。
        sendInitialState();
    });
    connect(m_client, &AssistClient::controlMessage, this, &AssistHost::handleControlMessage);
    connect(m_client, &AssistClient::binaryMessage, this, &AssistHost::handleBinary);
    connect(m_client, &AssistClient::stopped, this, [this](const QString &reason) {
        // 走到这里说明重连也放弃了。服务端那边自有它的超时/断开处理，不用我们
        // 再发一次 end。
        finishSession(reason, false, true);
    });
    connect(m_client, &AssistClient::errorOccurred, this, &AssistHost::errorOccurred);
}

AssistHost::~AssistHost()
{
    stop();
}

void AssistHost::start(const QString &sessionId, const QStringList &labels)
{
    if (m_active)
        stop();
    m_sessionId = sessionId;
    m_labels = labels;
    m_active = true;
    m_client->start(AssistClient::Mode::Session);
}

void AssistHost::stop()
{
    // 用户主动停止共享（或对象析构）。**不发 finished**：发出去的那个信号是给
    // 界面看"这次协助被别人/l 网络结束了"用的，主动停的那一方自己就知道。
    finishSession(QString(), true, false);
}

void AssistHost::finishSession(const QString &reason, bool endOnServer, bool notifyFinished)
{
    const bool wasActive = m_active;
    const QString sessionId = m_sessionId;
    m_active = false;
    m_sessionId.clear();
    m_peerOnline = false;
    m_client->stop();
    // **不管哪条路结束都要解锁本地输入**：控制权在协助方手里时主人是敲不了字的，
    // 会话一结束（对方离开 / 网络断了 / 超时）就必须还给他，否则他的终端就废了。
    // 这里漏过一次：`stopped`（重连放弃）那条路只置了 m_active=false，没解锁——
    // 协助方掉线而不是正常退出时，主人会发现自己的终端再也敲不进字。
    if (m_terminal != nullptr)
        m_terminal->setLocalInputEnabled(true);
    if (endOnServer && !sessionId.isEmpty()) {
        // 告诉服务端"这次协助结束"（幂等）。**失败不管也不提示**：本地已经结束
        // 了，这个请求失败不影响这个事实，用户不需要知道。
        m_api->end(sessionId, QStringLiteral("owner_ended"),
                   [](bool, const QJsonObject &, const QString &) {});
    }
    if (notifyFinished && wasActive)
        emit finished(reason.isEmpty() ? tr("协助已结束") : reason);
}

void AssistHost::setTerminal(TermWidget *terminal)
{
    for (const QMetaObject::Connection &connection : m_tapConnections)
        disconnect(connection);
    m_tapConnections.clear();

    m_terminal = terminal;
    if (m_terminal == nullptr)
        return;

    // 输出 tap：终端收到的字节（本地 pty 或 SSH 流，两条路都经过 feedIncoming）
    // 原样转给协助方。
    m_tapConnections << connect(m_terminal, &TermWidget::incomingData, this,
                                [this](const QByteArray &data) { onTerminalOutput(data); });
    // 本地输入的 tap 只在外部流模式（SSH）下会发；pty 模式（本地终端）下主人的
    // 输入直接进 pty，**不经过任何信号**——所以"禁止主人本地输入"这件事必须由
    // TermWidget 自己门控（见 applyInputGate()），不能只靠这里不转发。
    m_tapConnections << connect(m_terminal, &TermWidget::outgoingData, this,
                                [this](const QByteArray &data) {
                                    if (m_injectingRemoteInput || !m_active)
                                        return;
                                    QString error;
                                    if (!m_client->sendTerminalData(assistproto::BinaryType::TerminalInput,
                                                                     data, &error))
                                        emit errorOccurred(error);
                                });
    applyInputGate();
    // 主人窗口尺寸变了 → 网格变了 → 重发 meta，让协助方换网格。**不重发
    // 快照**：网格变化时 libvterm 会把已有内容自己重排，两端手里的字节流是一样的，
    // 重排出来的结果也就一样。
    m_tapConnections << connect(m_terminal, &TermWidget::resizeRequested, this,
                                [this](int cols, int rows) { onGridChanged(cols, rows); });

    // 已经连着但终端是后挂上来的（调用方先 start() 后 setTerminal()）：那一次
    // 握手时没有终端，meta/快照都没发出去，这里补一次。不然要等到对端上线、
    // 或者主人拖一下窗口才会补上——表面现象是"连上了但协助方屏幕是空的"。
    if (m_active && m_client->isConnected())
        sendInitialState();
}

void AssistHost::requestScope(const QString &scope)
{
    if (!m_active)
        return;
    m_api->setScope(m_sessionId, scope, [](bool, const QJsonObject &, const QString &) {});
}

void AssistHost::requestControlHolder(const QString &holder)
{
    if (!m_active)
        return;
    m_api->setControlHolder(m_sessionId, holder, [](bool, const QJsonObject &, const QString &) {});
}

void AssistHost::onTerminalOutput(const QByteArray &data)
{
    if (!m_active)
        return;
    QString error;
    if (!m_client->sendTerminalData(assistproto::BinaryType::TerminalOutput, data, &error)) {
        // 终端字节不能丢（设计 §6.3）：宁可结束这次协助并说清原因，也不要让
        // 协助方看到一个"缺了几行"的终端——那比断开更危险（他可能据此下判断）。
        emit errorOccurred(error);
        stop();
    }
}

void AssistHost::handleBinary(int type, quint32 /*seq*/, const QByteArray &payload)
{
    if (type != int(assistproto::BinaryType::TerminalInput))
        return;
    if (m_terminal == nullptr)
        return;
    if (m_holder != QLatin1String("helper"))
        return; // 服务端已经拦了一道，这里再兜一层（本地状态可能还没同步到）
    m_injectingRemoteInput = true;
    m_terminal->sendRemoteInput(payload);
    m_injectingRemoteInput = false;
}

void AssistHost::handleControlMessage(const QJsonObject &message)
{
    const QString kind = message.value(QStringLiteral("t")).toString();

    if (kind == QLatin1String(assistproto::msg::kPresence)) {
        const bool online = message.value(QStringLiteral("online")).toBool();
        if (online != m_peerOnline) {
            m_peerOnline = online;
            emit peerOnlineChanged(online);
        }
        if (online)
            sendInitialState();
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kScope)) {
        m_scope = message.value(QStringLiteral("scope")).toString(m_scope);
        m_holder = message.value(QStringLiteral("holder")).toString(m_holder);
        applyInputGate();
        emit scopeChanged(m_scope);
        emit controlChanged(m_holder);
        sendMeta();
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kControl)) {
        m_holder = message.value(QStringLiteral("holder")).toString(m_holder);
        applyInputGate();
        emit controlChanged(m_holder);
        sendMeta();
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kInputRejected)) {
        emit inputRejected(message.value(QStringLiteral("reason")).toString());
        return;
    }
    if (kind == QLatin1String(assistproto::msg::kBye)) {
        finishSession(assistproto::endReasonText(message.value(QStringLiteral("reason")).toString()), false,
                      true);
        return;
    }
}

void AssistHost::applyInputGate()
{
    if (m_terminal == nullptr)
        return;
    // 控制权在协助方 → 锁本地输入；只读（view）时控制权必然在主人手里（服务端
    // 降 scope 时会连带收回控制权），所以这里只看 holder。
    m_terminal->setLocalInputEnabled(m_holder != QLatin1String("helper"));
}

void AssistHost::onGridChanged(int cols, int rows)
{
    if (!m_active || cols <= 0 || rows <= 0)
        return;
    // 只在网格真的变了才发：拖动窗口时 resizeRequested 会连续触发，每个像素
    // 发一条 meta 既浪费带宽，又会让协助方那边反复重排整屏。
    if (cols == m_metaCols && rows == m_metaRows)
        return;
    sendMeta();
}

void AssistHost::sendMeta()
{
    if (!m_active || m_terminal == nullptr)
        return;
    QJsonObject meta;
    meta[QStringLiteral("t")] = QLatin1String(assistproto::msg::kMeta);
    meta[QStringLiteral("kind")] = QStringLiteral("terminal");
    // 网格尺寸给协助方：他那边 setFixedGrid() 用这两个值渲染，两端才是同一屏
    // （见 TermWidget::setFixedGrid() 的说明）。
    meta[QStringLiteral("cols")] = m_terminal->gridColumns();
    meta[QStringLiteral("rows")] = m_terminal->gridRows();
    meta[QStringLiteral("labels")] = QJsonArray::fromStringList(m_labels);
    m_metaCols = m_terminal->gridColumns();
    m_metaRows = m_terminal->gridRows();
    m_client->sendControl(meta);
}

void AssistHost::sendSnapshot()
{
    if (!m_active || m_terminal == nullptr)
        return;
    // 协助方只能看到"他连上之后"新产生的字节，主人之前已经打在屏幕上的内容
    // （提示符、"我刚敲了什么"、那段报错）他看不到——而那恰恰是"帮我看下这个
    // 报错"里最要紧的部分。所以握手时补一屏：把当前可见屏幕导成一段等价
    // ANSI，当成普通终端输出发过去（那边就是一个 TermWidget，照单全收）。
    // 空快照不发：屏幕本来就是空的，省一次传输。
    const QByteArray snapshot = m_terminal->snapshotAnsi();
    if (snapshot.isEmpty())
        return;
    QString error;
    if (!m_client->sendTerminalData(assistproto::BinaryType::TerminalOutput, snapshot, &error))
        emit errorOccurred(error);
}

void AssistHost::sendInitialState()
{
    // **顺序有意义**：先 meta（对端据此把网格设成主人的尺寸），再快照（那段
    // 字节要按正确的行列数解析，否则换行位置就跟主人对不上了）。两条走的是同一
    // 条 WS，服务端按到达顺序转发，所以这里的先后就是对端的先后。
    sendMeta();
    sendSnapshot();
}
