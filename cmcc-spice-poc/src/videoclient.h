#pragma once

#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QString>

#include <memory>

class QTcpSocket;
class QTimer;
class H264VideoDecoder;

// VideoClient:连接 host 侧 cmcc_host_recorder 监听的视频端口,按约定协议
// 完成握手(TCP 连上就发 40 字节鉴权 token,不需要额外长度前缀/应答),
// 然后把收到的裸 H264 Annex-B 字节流喂给 H264VideoDecoder,解码出来的每
// 一帧通过 frameReady(QImage) 信号交给上层(SpiceView)去画。
//
// 完全基于 QTcpSocket 的事件驱动 I/O,不需要额外线程——数据到达时 Qt 的
// 事件循环会调 onReadyRead(),网络层面 Qt 原生支持异步,不需要像
// SpiceClient 桥接 GLib 主循环那样搞轮询。
//
// 连接时机:按协议约定,应该在 SpiceClient 的 main channel 连上之后再连
// 这个视频端口(main.cpp 里连的 SpiceClient::connected() 信号触发)。
class VideoClient : public QObject
{
    Q_OBJECT

public:
    explicit VideoClient(QObject *parent = nullptr);
    ~VideoClient() override;

    // token 必须是恰好 40 字节的原始二进制(HMAC token,格式见 host 侧
    // auth.h 的说明)。这个类本身不知道、也不需要知道生成 token 用的共享
    // 密钥——token 应该由 web 后端连同 host 地址、视频端口等连接信息一起
    // 下发给客户端,这里只是原样转发。
    void connectToHost(const QString &host, quint16 port, const QByteArray &token);

    // 主动断开,同时停止自动重连(见下面 attemptReconnect 的说明)。
    void disconnectFromHost();

signals:
    void frameReady(QImage frame);
    // TCP 连上、token 已发送(不代表鉴权通过——鉴权失败的话 host 侧会直接
    // 断开连接,那种情况下走的是 disconnected() 信号,不会走这里)。
    void connected();
    // willRetry:这次断开之后,这个类内部还会不会自动重连。之前这里没有
    // 这个参数,上层(main.cpp)只能无条件地展示"2 秒后自动重连"——但如果
    // 是鉴权被明确拒绝(常见原因是启动时那份 token 已经过期,见
    // kAuthRejectedMarker 的说明)导致的断开,内部已经决定不再重连了(重试
    // 用的还是同一份必然继续失效的 token,重试没有意义),这时候继续显示
    // "2 秒后自动重连"是误导性的——加这个参数让上层能展示准确的状态。
    void disconnected(bool willRetry);
    void errorOccurred(QString message);

private slots:
    void onSocketConnected();
    void onReadyRead();
    void onSocketErrorOccurred();
    void onSocketDisconnected();
    void attemptReconnect();

private:
    QTcpSocket *m_socket = nullptr;
    std::unique_ptr<H264VideoDecoder> m_decoder;
    QTimer *m_reconnectTimer = nullptr;

    QByteArray m_token;
    QString m_host;
    quint16 m_port = 0;

    // 主动调用 disconnectFromHost() 时置位,区分"用户/上层主动断开,不要
    // 重连"和"连接意外断开(比如 host 侧检测到虚拟机分辨率变化,主动踢掉
    // 客户端逼它重连——见 host 侧 main.cpp 的说明),意外断开的话这里会
    // 自动重连,不需要上层操心。
    bool m_userInitiatedDisconnect = false;

    // ---- 鉴权明确拒绝检测(见 host 侧 video_server.cpp 里 kAuthRejectedMarker
    // 的详细注释)----
    //
    // 协议约定:握手成功的情况下,host 侧不会发任何额外的"鉴权通过"应答,
    // 直接开始吐 H264 裸流;只有鉴权明确失败(token 完整收到但校验不通过)
    // 时才会在关闭连接前先回写这个固定的 16 字节魔数。也就是说,同一个
    // 连接收到的最开始这几个字节,到底是"魔数"还是"正常的视频流数据",要等
    // 攒够 kAuthRejectedMarkerSize 字节(或者提前断开)才能判断——不能只看
    // 第一次 onReadyRead() 到了多少字节就下结论,TCP 不保证一次 write()
    // 对应一次 read() 收满,有可能分成好几次小块到达。
    //
    // !!! 这个字节序列必须和 cmcc-host-recorder/src/video_server.cpp 里的
    // 同名常量保持逐字节一致,两边是独立的两个项目,没有共享头文件,改一边
    // 记得改另一边。!!!
    static constexpr char kAuthRejectedMarker[] = "CMCC_AUTH_REJECT";
    static constexpr int kAuthRejectedMarkerSize = sizeof(kAuthRejectedMarker) - 1;

    // 还没攒够 kAuthRejectedMarkerSize 字节、还判断不出这个连接是"鉴权被
    // 拒绝"还是"正常视频流"之前,收到的字节先存在这里,不直接喂给解码器
    // (万一真是魔数,不能让这几个字节污染了解码器状态)。每次新连接建立
    // (onSocketConnected())时清空、重新开始判断。
    QByteArray m_pendingFirstBytes;
    bool m_authOutcomeDecided = false;

    // 上一次断开是不是因为鉴权被明确拒绝——是的话 onSocketDisconnected()
    // 不会启动自动重连(用同一份必然继续失效的 token 重试没有意义),并且
    // 处理完这一次之后会自动复位,不影响以后调用方换了新 token 再手动调
    // connectToHost() 的正常使用。
    bool m_authRejected = false;
};
