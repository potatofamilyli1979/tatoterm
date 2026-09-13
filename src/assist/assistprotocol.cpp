#include "assist/assistprotocol.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace assistproto
{
namespace
{
void appendUint32(QByteArray *out, quint32 value)
{
    // **大端**：协议里所有数字都是网络序，跟 SOCKS5/HTTP 那套一致；小端机器上
    // 直接 memcpy 会写反（proxydialer.cpp 里踩过一次同类问题，见那里的注释）。
    out->append(char((value >> 24) & 0xFF));
    out->append(char((value >> 16) & 0xFF));
    out->append(char((value >> 8) & 0xFF));
    out->append(char(value & 0xFF));
}

quint32 readUint32(const char *data)
{
    return (quint32(quint8(data[0])) << 24) | (quint32(quint8(data[1])) << 16) |
           (quint32(quint8(data[2])) << 8) | quint32(quint8(data[3]));
}
} // namespace

QByteArray encodeBinary(BinaryType type, quint32 seq, const QByteArray &payload)
{
    QByteArray out;
    out.reserve(kHeaderSize + payload.size());
    out.append(char(kMagic));
    out.append(char(type));
    out.append(char(0)); // flags
    out.append(char(0)); // reserved
    appendUint32(&out, seq);
    appendUint32(&out, quint32(payload.size()));
    out.append(payload);
    return out;
}

bool decodeBinary(const QByteArray &data, BinaryType *type, quint32 *seq, QByteArray *payload)
{
    if (data.size() < kHeaderSize)
        return false;
    if (quint8(data.at(0)) != kMagic)
        return false;
    const quint32 len = readUint32(data.constData() + 8);
    if (quint32(data.size() - kHeaderSize) != len)
        return false;
    if (type != nullptr)
        *type = static_cast<BinaryType>(quint8(data.at(1)));
    if (seq != nullptr)
        *seq = readUint32(data.constData() + 4);
    if (payload != nullptr)
        *payload = data.mid(kHeaderSize);
    return true;
}

QByteArray encodeFramePayload(const QImage &image, int maxLongSide, int jpegQuality, QSize *encodedSize)
{
    if (image.isNull())
        return QByteArray();

    // 超过长边上限先等比缩小：带宽按面积平方下降，1080p 缩到 1280 长边能省一半
    // 以上。缩小用 FastTransformation——协助场景下画面糊一点无所谓，CPU 省下来
    // 给终端更重要。
    QImage source = image;
    if (maxLongSide > 0 && qMax(source.width(), source.height()) > maxLongSide)
        source = source.scaled(maxLongSide, maxLongSide, Qt::KeepAspectRatio, Qt::FastTransformation);

    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    if (!source.save(&buffer, "JPEG", jpegQuality))
        return QByteArray();

    QByteArray payload;
    appendUint32(&payload, quint32(source.width()));
    appendUint32(&payload, quint32(source.height()));
    payload.append(jpeg);
    if (encodedSize != nullptr)
        *encodedSize = source.size();
    return payload;
}

bool decodeFramePayload(const QByteArray &payload, QImage *image, QSize *frameSize)
{
    QSize size;
    if (!framePayloadSize(payload, &size))
        return false;
    if (frameSize != nullptr)
        *frameSize = size;
    if (image == nullptr)
        return true;
    if (!image->loadFromData(payload.mid(8), "JPEG"))
        return false;
    return true;
}

bool framePayloadSize(const QByteArray &payload, QSize *frameSize)
{
    if (payload.size() <= 8)
        return false;
    const quint32 width = readUint32(payload.constData());
    const quint32 height = readUint32(payload.constData() + 4);
    // 0 尺寸或者离谱的尺寸都当成坏帧：后者可能是被截断/拼错的载荷，拿去
    // scaled() 会直接吃内存。
    if (width == 0 || height == 0 || width > 16384 || height > 16384)
        return false;
    if (frameSize != nullptr)
        *frameSize = QSize(int(width), int(height));
    return true;
}

QUrl wsUrlFor(const QString &serverBaseUrl, const QString &path)
{
    QUrl base(serverBaseUrl.trimmed());
    if (!base.isValid() || base.host().isEmpty())
        return QUrl();
    QUrl url;
    // http → ws、https → wss。其它 scheme（比如用户手滑写成 ftp://）一律拒绝，
    // 不要猜。
    const QString scheme = base.scheme().toLower();
    if (scheme == QStringLiteral("http"))
        url.setScheme(QStringLiteral("ws"));
    else if (scheme == QStringLiteral("https"))
        url.setScheme(QStringLiteral("wss"));
    else
        return QUrl();
    url.setHost(base.host());
    if (base.port() > 0)
        url.setPort(base.port());
    // path 里已经带了前导斜杠；serverBaseUrl 是 "http://host:port"（无尾斜杠，
    // SyncClient::setServerBaseUrl() 会归一化掉），所以直接拼即可。
    url.setPath(path);
    return url;
}

QString endReasonText(const QString &reason)
{
    // 文案走 QCoreApplication::translate() 而不是 tr()：这是命名空间里的自由
    // 函数，套一个 tr() 包装函数的话 lupdate 会把字符串全当没看见（proxy 那轮
    // 踩过，见 tools/i18n/dicts/12-proxy.py 的说明），翻译字典里就会少一条，
    // 界面上直接显示英文原文。
    //
    // **上下文必须是字面量**：写成 `static const char *kContext = "AssistProtocol";`
    // 再传变量，lupdate 认不出上下文、这些串**一条都不会进 .ts**（实测过——
    // 探测 lupdate 输出时发现 `主人结束了协助` 不在里面）。所以这里每一条都写字面量，
    // 不要为了"少重复一个字符串"把它提出去。
    if (reason == QLatin1String("owner_ended"))
        return QCoreApplication::translate("AssistProtocol", "主人结束了协助");
    if (reason == QLatin1String("helper_ended"))
        return QCoreApplication::translate("AssistProtocol", "协助方结束了协助");
    if (reason == QLatin1String("peer_left"))
        return QCoreApplication::translate("AssistProtocol", "对方离开了协助会话");
    if (reason == QLatin1String("owner_disconnected"))
        return QCoreApplication::translate("AssistProtocol", "主人断开了连接");
    if (reason == QLatin1String("declined"))
        return QCoreApplication::translate("AssistProtocol", "协助请求被拒绝");
    if (reason == QLatin1String("expired"))
        return QCoreApplication::translate("AssistProtocol", "协助会话已超时");
    if (reason == QLatin1String("session_ended"))
        return QCoreApplication::translate("AssistProtocol", "协助会话已结束");
    return reason;
}

} // namespace assistproto
