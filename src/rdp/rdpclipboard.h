#pragma once

#include <QByteArray>
#include <QString>

// RDP cliprdr 的文本编码：CF_UNICODETEXT 使用 UTF-16LE、以 NUL 结尾。
// 单独抽出来是为了能在没有 RDP 服务端的环境里做 roundtrip 单测。
namespace rdpclipboard
{
QByteArray encodeUnicodeText(const QString &text);
QString decodeUnicodeText(const QByteArray &data);
} // namespace rdpclipboard
