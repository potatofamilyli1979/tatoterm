#include "videoclient.h"
#include "h264videodecoder.h"

#include <QDebug>
#include <QTcpSocket>
#include <QTimer>

namespace {
// 意外断开(比如 host 侧因为分辨率变化主动踢人)之后,隔多久自动重连一次。
// 固定延迟就够用——这是内网/同机场景,不需要退避算法;万一 host 侧程序
// 还没起来或者配置有问题,每 2 秒重试一次不会造成什么负担,配置修好之后
// 会自然重连成功,不需要人工干预。
constexpr int kReconnectDelayMs = 2000;
} // namespace

VideoClient::VideoClient(QObject *parent) : QObject(parent), m_decoder(std::make_unique<H264VideoDecoder>())
{
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, &VideoClient::onSocketConnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &VideoClient::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &VideoClient::onSocketDisconnected);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(m_socket, &QTcpSocket::errorOccurred, this, &VideoClient::onSocketErrorOccurred);
#else
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::error), this,
            &VideoClient::onSocketErrorOccurred);
#endif

    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    connect(m_reconnectTimer, &QTimer::timeout, this, &VideoClient::attemptReconnect);

    // 视频这条连接对延迟敏感,跟 host 侧 video_server.cpp 里给客户端 socket
    // 配置 TCP_NODELAY 是同一个道理,客户端这边也关掉 Nagle。
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
}

VideoClient::~VideoClient()
{
    disconnectFromHost();
}

void VideoClient::connectToHost(const QString &host, quint16 port, const QByteArray &token)
{
    m_host = host;
    m_port = port;
    m_token = token;
    m_userInitiatedDisconnect = false;

    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }
    qDebug() << "[VideoClient] 连接视频端口" << host << port;
    m_socket->connectToHost(host, port);
}

void VideoClient::disconnectFromHost()
{
    m_userInitiatedDisconnect = true;
    m_reconnectTimer->stop();
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->disconnectFromHost();
    }
}

void VideoClient::onSocketConnected()
{
    qDebug() << "[VideoClient] TCP 已连接,发送鉴权 token(" << m_token.size() << "字节)";
    // 每次新连接(不管是第一次连接还是自动重连)都要重新开始"这个连接开头
    // 收到的是魔数还是正常视频数据"的判断,不能沿用上一个连接留下的状态。
    m_pendingFirstBytes.clear();
    m_authOutcomeDecided = false;
    m_socket->write(m_token);
    emit connected();
}

void VideoClient::onReadyRead()
{
    const QByteArray chunk = m_socket->readAll();

    if (m_authOutcomeDecided) {
        m_decoder->feed(reinterpret_cast<const uint8_t *>(chunk.constData()),
                         static_cast<size_t>(chunk.size()),
                         [this](const QImage &frame) { emit frameReady(frame); });
        return;
    }

    // 还没判断出这个连接开头是"鉴权拒绝魔数"还是正常视频数据——见
    // videoclient.h 里 kAuthRejectedMarker/m_pendingFirstBytes 的详细注释。
    m_pendingFirstBytes.append(chunk);
    if (m_pendingFirstBytes.size() < kAuthRejectedMarkerSize) {
        return; // 还没攒够,继续等,先不喂给解码器
    }

    m_authOutcomeDecided = true;
    const bool isRejectMarker =
        m_pendingFirstBytes.left(kAuthRejectedMarkerSize) ==
        QByteArray(kAuthRejectedMarker, kAuthRejectedMarkerSize);
    if (isRejectMarker) {
        m_authRejected = true;
        m_pendingFirstBytes.clear();
        qWarning() << "[VideoClient] 视频端口鉴权被明确拒绝(token 无效或已过期),停止自动重连";
        emit errorOccurred(QStringLiteral(
            "视频鉴权失败:token 无效或已过期,需要重新获取连接凭证后重新启动客户端"));
        m_socket->disconnectFromHost();
        return;
    }

    // 不是拒绝魔数,是正常的视频流数据——把攒着的这部分连同后面正常走
    // feed() 喂给解码器,这个连接以后的数据不用再经过这段判断逻辑。
    const QByteArray toFeed = m_pendingFirstBytes;
    m_pendingFirstBytes.clear();
    m_decoder->feed(reinterpret_cast<const uint8_t *>(toFeed.constData()),
                     static_cast<size_t>(toFeed.size()),
                     [this](const QImage &frame) { emit frameReady(frame); });
}

void VideoClient::onSocketErrorOccurred()
{
    emit errorOccurred(m_socket->errorString());
}

void VideoClient::onSocketDisconnected()
{
    qDebug() << "[VideoClient] 视频连接断开"
             << (m_userInitiatedDisconnect ? "(主动断开)"
                                            : (m_authRejected ? "(鉴权被拒绝)" : "(意外断开)"));

    // 理论上只有真正的网络异常(比如刚建好连接就掉线)才会出现"判断还没做出
    // 就断开了、手头还攒着不足 kAuthRejectedMarkerSize 字节"的情况——正常
    // 视频流的第一个 TCP 段远超过这个长度,拒绝魔数发送之后 host 侧也是
    // 立刻关连接,不会停在中间。这种边缘情况按普通数据处理,不要静默丢弃。
    if (!m_authOutcomeDecided && !m_pendingFirstBytes.isEmpty()) {
        const QByteArray leftover = m_pendingFirstBytes;
        m_pendingFirstBytes.clear();
        m_decoder->feed(reinterpret_cast<const uint8_t *>(leftover.constData()),
                         static_cast<size_t>(leftover.size()),
                         [this](const QImage &frame) { emit frameReady(frame); });
    }

    const bool willRetry = !m_userInitiatedDisconnect && !m_authRejected;
    emit disconnected(willRetry);

    if (willRetry) {
        m_reconnectTimer->start(kReconnectDelayMs);
    }
    // 复位:不影响以后调用方拿到新 token 再手动调 connectToHost() 的正常
    // 使用(那时候 onSocketConnected() 也会重新走一遍,但这里先复位更保险,
    // 避免万一中间状态被其它路径提前查询到旧值)。
    m_authRejected = false;
}

void VideoClient::attemptReconnect()
{
    if (m_userInitiatedDisconnect || m_host.isEmpty()) {
        return;
    }
    qDebug() << "[VideoClient] 尝试重连视频端口" << m_host << m_port;
    m_socket->connectToHost(m_host, m_port);
}
