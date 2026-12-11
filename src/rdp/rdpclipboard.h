#pragma once

#include <QByteArray>
#include <QImage>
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
// CF_DIB / CF_DIBV5 的 BITMAPINFOHEADER + 像素数据（不含 BMP 的 14 字节
// 文件头）。QImage 负责生成/解析 BMP；这里只做文件头剥离/补回。
QByteArray encodeDib(const QImage &image);
QImage decodeDib(const QByteArray &data);
} // namespace rdpclipboard
