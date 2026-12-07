#include "rdp/rdpclipboard.h"

#include <QChar>
#include <QStringDecoder>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <iconv.h>
#endif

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

QByteArray encodeAnsiText(const QString &text)
{
    QByteArray out;
#ifdef Q_OS_WIN
    const int length = WideCharToMultiByte(CP_ACP, 0, reinterpret_cast<LPCWSTR>(text.utf16()),
                                           text.size(), nullptr, 0, nullptr, nullptr);
    if (length > 0) {
        out.resize(length);
        WideCharToMultiByte(CP_ACP, 0, reinterpret_cast<LPCWSTR>(text.utf16()), text.size(),
                            out.data(), length, nullptr, nullptr);
    }
#else
    iconv_t cd = iconv_open("GBK", "UTF-8");
    if (cd != reinterpret_cast<iconv_t>(-1)) {
        const QByteArray utf8 = text.toUtf8();
        size_t inLeft = static_cast<size_t>(utf8.size());
        char *in = const_cast<char *>(utf8.constData());
        out.resize(utf8.size() * 3 + 1);
        size_t outLeft = static_cast<size_t>(out.size());
        char *outPtr = out.data();
        const size_t converted = iconv(cd, &in, &inLeft, &outPtr, &outLeft);
        const bool ok = converted != static_cast<size_t>(-1) && inLeft == 0;
        out.resize(static_cast<int>(outPtr - out.constData()));
        iconv_close(cd);
        if (!ok)
            out = text.toLatin1();
    } else {
        out = text.toLatin1();
    }
#endif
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
