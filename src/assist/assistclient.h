#pragma once

#include <QByteArray>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QSize>
#include <QString>
#include <functional>

#include "assist/assistprotocol.h"

class QTimer;
class QWebSocket;

// 一条协助用的 WebSocket 连接（设计见 docs/REMOTE_ASSIST.md §6）。
//
// 两种用途，同一个实现：
//   * Notify  —— 账号级的通知口（/ws/notify/），登录期间常连着，用来秒收
//                 "有人请你协助"这类事件。凭据是 JWT access token（会过期，
//                 所以每次重连都要重新取）。
//   * Session —— 某一次协助会话的数据口（/ws/assist/），凭据是服务端 accept
//                 时签发的短时 token。两端各连一条。
//
// **这一类只管连接本身**：取凭据、心跳、重连退避、收发帧格式。谁该发什么、
// 什么时候该结束会话是 AssistHost/AssistViewerSession 的事。
class AssistClient : public QObject
{
    Q_OBJECT

public:
    enum class Mode { Notify, Session };

    // 取凭据的方式，由上层注入：
    //   Notify  → 接 SyncClient::withAccessToken()（必要时先刷新一次）
    //   Session → 调 REST accept（重连时要重新换一个 ws_token）
    // 拿不到 token 时调 onError，这一轮连接就放弃（是否重试由本类的退避逻辑决定）。
    using TokenFetcher = std::function<void(std::function<void(const QString &token)> onToken,
                                            std::function<void(const QString &error)> onError)>;

    explicit AssistClient(QObject *parent = nullptr);
    ~AssistClient() override;

    // 空字符串 = 用 serverconfig::baseUrl()（设置页那份）。
    void setServerBaseUrl(const QString &url);
    void setTokenFetcher(TokenFetcher fetcher);

    void start(Mode mode);
    // 主动停（关窗口/会话结束）。**不会**再重连，也不会发 stopped()——调用方
    // 自己知道自己停了。
    void stop();

    bool isConnected() const;
    Mode mode() const { return m_mode; }
    // 还没写出去的字节数。画面帧靠它做背压（见 sendFrame()）。
    qint64 pendingBytes() const;

    // 控制消息（JSON）。未连接时返回 false，调用方自己决定丢弃还是缓存。
    bool sendControl(const QJsonObject &message);
    // 终端字节：**永不丢弃**。缓冲超过上限时返回 false 并填 error——上层应当
    // 结束会话并明确报错，而不是丢字节（丢字节会把终端状态搞坏，见设计 §6.3）。
    bool sendTerminalData(assistproto::BinaryType type, const QByteArray &bytes, QString *error);
    // 画面帧：**可丢**。缓冲里还积压着没发完的帧就直接跳过这一帧（返回 false，
    // 不算错误）——协助场景里"最新的一帧"才有意义，补发旧帧只会越积越多。
    bool sendFrame(const QImage &image, int maxLongSide, int jpegQuality, QSize *sentSize);

signals:
    // 服务端验签通过（带 role/scope/holder/peer 等信息，见 consumers.py）。
    void connectedOk(const QJsonObject &hello);
    void controlMessage(const QJsonObject &message);
    void binaryMessage(int type, quint32 seq, const QByteArray &payload);
    // 连接结束（对端断开、被服务端踢、心跳超时……）。reason 是给人看的一句话。
    // 自动重连期间**不发**这个信号——重连彻底放弃时才发。
    void stopped(const QString &reason);
    void errorOccurred(const QString &message);

private:
    void openConnection();
    void handleDisconnected(const QString &reason, bool retryable);
    void scheduleReconnect();
    void onHeartbeat();
    QString resolvedServerBaseUrl() const;

    Mode m_mode = Mode::Notify;
    TokenFetcher m_tokenFetcher;
    QString m_serverBaseUrl;
    QWebSocket *m_socket = nullptr;
    QTimer *m_heartbeatTimer = nullptr;
    QTimer *m_watchdogTimer = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    // 连续失败次数，用来做退避。连接成功清零。
    int m_failures = 0;
    // 出向二进制帧的序号（终端字节/画面帧共用一条递增序列，跟服务端无关，
    // 协助端用它判断中间丢了几帧）。**必须是成员**：放成函数内的 static 会让
    // 同进程的多个会话共用一个计数器（踩不到但没必要留这个坑）。
    quint32 m_binarySeq = 0;
    bool m_wantConnected = false; // start() 之后 / stop() 之前为 true
    bool m_handshakeDone = false; // 收到 hello-ok
    QString m_token;
};
