#pragma once

#include <QByteArray>
#include <QString>

// RDP cliprdr 的文本编码：CF_UNICODETEXT 使用 UTF-16LE、以 NUL 结尾。
// 单独抽出来是为了能在没有 RDP 服务端的环境里做 roundtrip 单测。
namespace rdpclipboard
{
QByteArray encodeUnicodeText(const QString &text);
QString decodeUnicodeText(const QByteArray &data);
// CF_TEXT 的旧式 ANSI 编码：Windows 用 CP_ACP，其它平台按 GBK（中文
// Windows Server 2008 的 ANSI 代码页）；转换失败退回 Latin-1。纯 ASCII 时
// 两种编码结果一致。
QByteArray encodeAnsiText(const QString &text);
} // namespace rdpclipboard
