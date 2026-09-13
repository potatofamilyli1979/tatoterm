#pragma once

#include <QByteArray>
#include <QImage>
#include <QJsonObject>
#include <QSize>
#include <QString>

// 团队远程协助的线协议（设计见 docs/REMOTE_ASSIST.md §6）。
//
// **两端共用这一个头**：主人侧（AssistHost）与协助侧（AssistViewerSession）都
// 从这里取枚举和编解码，协议只有一处定义——不然改了一端忘了另一端，表现是
// "连上了但什么都看不见"，很难查。
namespace assistproto
{

// ── 二进制载荷 ──────────────────────────────────────────────────────────
//
// 统一 12 字节头：
//   byte 0     magic 'T'
//   byte 1     type（下面的 BinaryType）
//   byte 2     flags（bit0 = 关键帧起点，其余保留）
//   byte 3     reserved
//   byte 4-7   seq：uint32 递增，协助端用来发现"中间丢了几帧"
//   byte 8-11  len：uint32 载荷长度
enum class BinaryType : quint8 {
    TerminalOutput = 1, // 主机 → 协助端：终端原始字节（喂 vterm）
    TerminalInput = 2,  // 协助端 → 主机：终端原始字节（写进 pty / SSH 流）
    Frame = 3,          // 主机 → 协助端：画面帧（宽4 高4 + JPEG）
};

inline constexpr quint8 kMagic = 'T';
inline constexpr int kHeaderSize = 12;

// 画面帧的默认档位。协助是"看明白 + 偶尔操作"，不需要 60fps：
//   帧率 8fps、JPEG 质量 60、长边上限 1600——静态桌面几乎不发帧，动的场景
//   大概 0.5–2 Mbps。设置页后面可以做成可调（见设计 §7.3）。
inline constexpr int kDefaultFrameIntervalMs = 125;
inline constexpr int kDefaultJpegQuality = 60;
inline constexpr int kDefaultMaxLongSide = 1600;

QByteArray encodeBinary(BinaryType type, quint32 seq, const QByteArray &payload);
// 解析失败（长度不够 / magic 不对 / len 与实长不符）返回 false。
bool decodeBinary(const QByteArray &data, BinaryType *type, quint32 *seq, QByteArray *payload);

// 画面帧载荷 = 宽(4, 大端) + 高(4, 大端) + JPEG 数据。
// image 为空或编码失败返回空 QByteArray。
QByteArray encodeFramePayload(const QImage &image, int maxLongSide, int jpegQuality, QSize *encodedSize);
bool decodeFramePayload(const QByteArray &payload, QImage *image, QSize *frameSize);

// 帧载荷里读出来的尺寸（不解码图像本体，用于按 seq 判断"这帧是不是最新的"）。
bool framePayloadSize(const QByteArray &payload, QSize *frameSize);

// ── 文本（控制）消息的 t 值 ─────────────────────────────────────────────
// 只列常量、不做强类型包装：消息都是 QJsonObject，字段少、两端都要能宽松处理
// （收到不认识的 t 直接忽略，方便以后加字段而不破坏老客户端）。
namespace msg
{
inline constexpr char kHello[] = "hello";             // 客户端 → 服务端（第一条，带 token）
inline constexpr char kHelloOk[] = "hello-ok";        // 服务端 → 客户端
inline constexpr char kAuthOk[] = "auth-ok";          // 通知口认证成功
inline constexpr char kError[] = "error";
inline constexpr char kReady[] = "ready";
inline constexpr char kPresence[] = "presence";       // 对端上线/下线
inline constexpr char kMeta[] = "meta";               // 主机 → 协助端：网格/帧尺寸等
inline constexpr char kInput[] = "input";             // 协助端 → 主机：鼠标/键盘
inline constexpr char kInputRejected[] = "input-rejected"; // 服务端因控制权不在手驳回
inline constexpr char kScope[] = "scope";             // 服务端广播：权限变化
inline constexpr char kControl[] = "control";         // 服务端广播：控制权移交
inline constexpr char kStats[] = "stats";             // 协助端 → 主机：实际帧率/带宽
inline constexpr char kBye[] = "bye";
inline constexpr char kPing[] = "ping";
// 通知口（/ws/notify/）的事件：邀请、被接受、被拒绝
inline constexpr char kAssistRequest[] = "assist-request";
inline constexpr char kAssistAccepted[] = "assist-accepted";
inline constexpr char kAssistDeclined[] = "assist-declined";
} // namespace msg

// 把服务器基地址（http://host:port 或 https://...）转成 WS 端点。
// path 传 "/ws/assist/" 或 "/ws/notify/"；转换失败返回空 QUrl。
QUrl wsUrlFor(const QString &serverBaseUrl, const QString &path);

// 服务端的结束原因代码（`bye` 消息的 reason、`AssistSession.end_reason`）→ 给人
// 看的一句话。两端共用这一个映射：服务端只存稳定的代码（要能进审计、要能改
// 文案、要能翻译），文案在这一处翻译。认不出来的代码原样返回——不编造一句
// "未知原因"，那样排查问题时反而丢信息。
QString endReasonText(const QString &reason);

} // namespace assistproto
