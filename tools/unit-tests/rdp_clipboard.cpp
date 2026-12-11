// RDP cliprdr 的 CF_UNICODETEXT 编解码（不需要 RDP 服务端）。
#include <QCoreApplication>
#include <QImage>
#include <cstdio>

#include "rdp/rdpclipboard.h"

namespace
{
int failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++failures;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString text = QStringLiteral("中文 ABC 😀");
    const QByteArray encoded = rdpclipboard::encodeUnicodeText(text);
    check(encoded.endsWith(QByteArray("\0\0", 2)), QStringLiteral("UTF-16LE 以 NUL 结尾"));
    check(encoded.size() == (text.size() + 1) * 2, QStringLiteral("长度 = (字符数+1)*2"),
          QString::number(encoded.size()));
    check(rdpclipboard::decodeUnicodeText(encoded) == text, QStringLiteral("中文/emoji roundtrip"));
    check(rdpclipboard::decodeUnicodeText(QByteArray()) == QString(), QStringLiteral("空数据"));

    // 带 BOM 的 UTF-16LE / UTF-16BE 也能解。
    QByteArray le("\xff\xfe", 2);
    le += encoded;
    check(rdpclipboard::decodeUnicodeText(le) == text, QStringLiteral("UTF-16LE BOM"));
    QByteArray be("\xfe\xff", 2);
    for (int i = 0; i + 1 < encoded.size(); i += 2) {
        be.append(encoded.at(i + 1));
        be.append(encoded.at(i));
    }
    check(rdpclipboard::decodeUnicodeText(be) == text, QStringLiteral("UTF-16BE BOM"));

    check(rdpclipboard::decodeUnicodeText(QByteArray("\x41", 1)).isEmpty(), QStringLiteral("奇数长度不越界"));

    const QByteArray ascii = rdpclipboard::encodeAnsiText(QStringLiteral("abc"));
    check(ascii == QByteArray("abc\0", 4), QStringLiteral("CF_TEXT ASCII 编码"), ascii.toHex());
#ifndef Q_OS_WIN
    const QByteArray gbk = rdpclipboard::encodeAnsiText(QStringLiteral("中文"));
    check(gbk == QByteArray::fromHex("d6d0cec400"), QStringLiteral("CF_TEXT GBK 编码"), gbk.toHex());
#endif

    QImage image(4, 3, QImage::Format_ARGB32);
    image.fill(QColor(0x12, 0x34, 0x56));
    image.setPixelColor(1, 1, QColor(0xab, 0xcd, 0xef));
    const QByteArray dib = rdpclipboard::encodeDib(image);
    check(!dib.isEmpty(), QStringLiteral("CF_DIB 编码非空"), QString::number(dib.size()));
    const QImage decoded = rdpclipboard::decodeDib(dib);
    check(decoded.size() == image.size(), QStringLiteral("CF_DIB 尺寸 roundtrip"));
    check(decoded.pixelColor(1, 1) == QColor(0xab, 0xcd, 0xef), QStringLiteral("CF_DIB 像素 roundtrip"));
    check(rdpclipboard::decodeDib(QByteArray()).isNull(), QStringLiteral("CF_DIB 空数据返回空图"));

    std::printf("\n%s（失败 %d 项）\n", failures == 0 ? "全部通过" : "有失败", failures);
    return failures == 0 ? 0 : 1;
}
