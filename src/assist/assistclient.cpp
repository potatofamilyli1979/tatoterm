#include "assist/assistclient.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QTimer>
#include <QWebSocket>

#include "core/serverurl.h"

namespace
{
// 心跳与超时。协助会话上可能几分钟没人操作（大家在看屏幕），所以心跳要能穿过
// nginx/daphne 各类 60s 级别的空闲超时（那边配的是 3600s，这里 30s 只是保险）。
constexpr int kHeartbeatIntervalMs = 30 * 1000;
// 超过这么久没收到任何消息（含 pong/业务消息）就当连接死了。为什么不依赖
// QWebSocket 自己的 disconnected：半死的 TCP（比如拔网线）在很多系统上要几十秒
// 才报错，中间客户端会一直以为自己是连着的。
constexpr int kWatchdogTimeoutMs = 90 * 1000;

// 重连退避：1s、2s、4s…最多 30s。**不设次数上限**（通知口可能整天连着，
// 服务端重启/换网之后应该自己恢复），但连续失败到一定次数会发一次
// errorOccurred，让界面能提示"连不上协助服务"。
constexpr int kReconnectBaseMs = 1000;
constexpr int kReconnectMaxMs = 30000;
constexpr int kFailuresBeforeNotify = 3;

// 背压阈值。
// 画面积压这么多就直接跳过新帧（画面可丢）。
constexpr qint64 kFrameBackpressureBytes = 1024 * 1024;
// 终端/输入字节积压到这个量说明对端真的卡死了。终端字节**不能丢**，所以这时候
// 只能让上层结束会话并报错（见设计 §6.3 的流控表）。
constexpr qint64 kTerminalHardLimitBytes = 1024 * 1024;
} // namespace

AssistClient::AssistClient(QObject *parent) : QObject(parent)
{
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);

    connect(m_socket, &QWebSocket::connected, this, [this]() {
        if (!m_wantConnected)
            return;
        // 第一条消息必须是 hello（token 不放 URL，见服务端 tokens.py 的说明）。
        QJsonObject hello;
        hello[QStringLiteral("t")] = QLatin1String(assistproto::msg::kHello);
        hello[QStringLiteral("token")] = m_token;
        hello[QStringLiteral("proto")] = 1;
        m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(hello).toJson(QJsonDocument::Compact)));
        m_watchdogTimer->start(kWatchdogTimeoutMs);
    });

    connect(m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &text) {
        m_watchdogTimer->start(kWatchdogTimeoutMs);
        const QJsonObject message = QJsonDocument::fromJson(text.toUtf8()).object();
        const QString kind = message.value(QStringLiteral("t")).toString();
        if (kind == QLatin1String(assistproto::msg::kHelloOk) ||
            kind == QLatin1String(assistproto::msg::kAuthOk)) {
            m_handshakeDone = true;
            m_failures = 0;
            m_heartbeatTimer->start(kHeartbeatIntervalMs);
            emit connectedOk(message);
            return;
        }
        if (kind == QLatin1String(assistproto::msg::kError)) {
            // 验签失败之类：服务端马上会关连接，这里给出可读原因，然后由
            // disconnected 那条路决定要不要重试。
            emit errorOccurred(message.value(QStringLiteral("reason")).toString());
            return;
        }
        if (kind == QLatin1String(assistproto::msg::kPing)) {
            QJsonObject pong;
            pong[QStringLiteral("t")] = QLatin1String(assistproto::msg::kPing);
            m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(pong).toJson(QJsonDocument::Compact)));
            return;
        }
        emit controlMessage(message);
    });

    connect(m_socket, &QWebSocket::binaryMessageReceived, this, [this](const QByteArray &data) {
        m_watchdogTimer->start(kWatchdogTimeoutMs);
        assistproto::BinaryType type = assistproto::BinaryType::TerminalOutput;
        quint32 seq = 0;
        QByteArray payload;
        if (!assistproto::decodeBinary(data, &type, &seq, &payload)) {
            emit errorOccurred(tr("收到格式不对的协助数据帧"));
            return;
        }
        emit binaryMessage(int(type), seq, payload);
    });

    connect(m_socket, &QWebSocket::disconnected, this, [this]() {
        m_handshakeDone = false;
        m_heartbeatTimer->stop();
        m_watchdogTimer->stop();
        handleDisconnected(tr("连接已断开"), /*retryable=*/true);
    });

    // Qt 6.5 起这个信号叫 errorOccurred（老的 error 还留着但标了 deprecated，
    // 编译会吃警告）。
    connect(m_socket, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!m_wantConnected)
            return;
        emit errorOccurred(m_socket->errorString());
    });

    m_heartbeatTimer = new QTimer(this);
    m_heartbeatTimer->setInterval(kHeartbeatIntervalMs);
    connect(m_heartbeatTimer, &QTimer::timeout, this, &AssistClient::onHeartbeat);

    m_watchdogTimer = new QTimer(this);
    m_watchdogTimer->setSingleShot(true);
    connect(m_watchdogTimer, &QTimer::timeout, this, [this]() {
        // 半死的连接：主动断掉走重连，别等 TCP 自己超时。
        if (m_socket->state() != QAbstractSocket::UnconnectedState)
            m_socket->abort();
        handleDisconnected(tr("长时间没有收到协助服务的消息"), /*retryable=*/true);
    });

    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
        if (m_wantConnected)
            openConnection();
    });
}

AssistClient::~AssistClient()
{
    // 置 false 再 abort：避免析构过程中触发 disconnected 里的重连逻辑，那时
    // 本对象的成员已经开始析构了。
    m_wantConnected = false;
    if (m_socket != nullptr) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
}

void AssistClient::setServerBaseUrl(const QString &url)
{
    m_serverBaseUrl = url.trimmed();
}

void AssistClient::setTokenFetcher(TokenFetcher fetcher)
{
    m_tokenFetcher = std::move(fetcher);
}

QString AssistClient::resolvedServerBaseUrl() const
{
    return m_serverBaseUrl.isEmpty() ? serverconfig::baseUrl() : m_serverBaseUrl;
}

void AssistClient::start(Mode mode)
{
    m_mode = mode;
    m_wantConnected = true;
    m_failures = 0;
    openConnection();
}

void AssistClient::stop()
{
    m_wantConnected = false;
    m_reconnectTimer->stop();
    m_heartbeatTimer->stop();
    m_watchdogTimer->stop();
    if (m_socket->state() != QAbstractSocket::UnconnectedState)
        m_socket->close();
}

bool AssistClient::isConnected() const
{
    return m_handshakeDone && m_socket->state() == QAbstractSocket::ConnectedState;
}

qint64 AssistClient::pendingBytes() const
{
    return m_socket->bytesToWrite();
}

void AssistClient::openConnection()
{
    if (!m_wantConnected)
        return;
    if (m_tokenFetcher == nullptr) {
        emit errorOccurred(tr("协助功能没有配置凭据获取方式"));
        return;
    }

    const QUrl url = assistproto::wsUrlFor(
        resolvedServerBaseUrl(),
        m_mode == Mode::Notify ? QStringLiteral("/ws/notify/") : QStringLiteral("/ws/assist/"));
    if (!url.isValid()) {
        emit errorOccurred(tr("服务器地址无效，无法连接协助服务"));
        return;
    }

    m_tokenFetcher(
        [this, url](const QString &token) {
            if (!m_wantConnected)
                return;
            m_token = token;
            m_socket->open(url);
        },
        [this](const QString &error) {
            // 拿不到凭据（没登录 / 刷新失败 / 会话已经被结束）——这一轮不连了，
            // 但保留重试：通知口的凭据可能是暂时性的网络问题，会话口可能是
            // 服务端恰好重启。
            emit errorOccurred(error);
            scheduleReconnect();
        });
}

void AssistClient::handleDisconnected(const QString &reason, bool retryable)
{
    if (retryable && m_wantConnected) {
        scheduleReconnect();
        return;
    }
    if (m_wantConnected)
        emit stopped(reason);
}

void AssistClient::scheduleReconnect()
{
    if (!m_wantConnected)
        return;
    ++m_failures;
    if (m_failures == kFailuresBeforeNotify) {
        // 只在第 3 次时提示一次，不然断网期间每 30 秒弹一次错误没人受得了。
        emit errorOccurred(tr("连不上协助服务，正在重试…"));
    }
    const int delay = qMin(kReconnectMaxMs, kReconnectBaseMs << qMin(m_failures - 1, 5));
    m_reconnectTimer->start(delay);
}

void AssistClient::onHeartbeat()
{
    QJsonObject ping;
    ping[QStringLiteral("t")] = QLatin1String(assistproto::msg::kPing);
    m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(ping).toJson(QJsonDocument::Compact)));
}

bool AssistClient::sendControl(const QJsonObject &message)
{
    if (m_socket->state() != QAbstractSocket::ConnectedState)
        return false;
    return m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact))) > 0;
}

bool AssistClient::sendTerminalData(assistproto::BinaryType type, const QByteArray &bytes, QString *error)
{
    if (m_socket->state() != QAbstractSocket::ConnectedState) {
        if (error != nullptr)
            *error = tr("协助连接已断开");
        return false;
    }
    if (m_socket->bytesToWrite() > kTerminalHardLimitBytes) {
        // 终端字节不能丢：与其檄檄丢一段把终端状态搞坏，不如明确失败，让上层
        // 结束这次协助并告诉用户原因（设计 §6.3）。
        if (error != nullptr)
            *error = tr("协助数据积压过多（对端长时间没响应），已中断本次协助");
        return false;
    }
    return m_socket->sendBinaryMessage(
               assistproto::encodeBinary(type, ++m_binarySeq, bytes)) > 0;
}

bool AssistClient::sendFrame(const QImage &image, int maxLongSide, int jpegQuality, QSize *sentSize)
{
    if (m_socket->state() != QAbstractSocket::ConnectedState)
        return false;
    // 画面可丢：还有一堆没发出去就先跳过这一帧。协助场景下"最新一帧"才有
    // 意义，补发旧帧只会让延迟越滚越大。
    if (m_socket->bytesToWrite() > kFrameBackpressureBytes)
        return false;
    const QByteArray payload = assistproto::encodeFramePayload(image, maxLongSide, jpegQuality, sentSize);
    if (payload.isEmpty())
        return false;
    return m_socket->sendBinaryMessage(
               assistproto::encodeBinary(assistproto::BinaryType::Frame, ++m_binarySeq, payload)) > 0;
}
