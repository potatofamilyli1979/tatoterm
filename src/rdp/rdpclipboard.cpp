#include "rdp/rdpclipboard.h"

#include <QChar>
#include <QStringDecoder>

namespace rdpclipboard
{
QByteArray encodeUnicodeText(const QString &text)
{
    QByteArray out;
    out.reserve((text.size() + 1) * 2);
    for (QChar ch : text) {
        const ushort value = ch.unicode();
        out.append(static_cast<char>(value & 0xff));
        out.append(static_cast<char>((value >> 8) & 0xff));
    }
    out.append('\0');
    out.append('\0');
    return out;
}

QString decodeUnicodeText(const QByteArray &data)
{
    if (data.isEmpty())
        return {};
    const auto *bytes = reinterpret_cast<const unsigned char *>(data.constData());
    int offset = 0;
    bool littleEndian = true;
    if (data.size() >= 2 && bytes[0] == 0xff && bytes[1] == 0xfe) {
        offset = 2;
    } else if (data.size() >= 2 && bytes[0] == 0xfe && bytes[1] == 0xff) {
        offset = 2;
        littleEndian = false;
    }
    const int units = (data.size() - offset) / 2;
    QString out;
    out.reserve(units);
    for (int i = 0; i < units; ++i) {
        const unsigned char lo = bytes[offset + i * 2];
        const unsigned char hi = bytes[offset + i * 2 + 1];
        const ushort value = littleEndian ? static_cast<ushort>(lo | (hi << 8))
                                          : static_cast<ushort>((lo << 8) | hi);
        if (value == 0)
            break;
        out.append(QChar(value));
    }
    return out;
}
} // namespace rdpclipboard
