#pragma once

// 中文字体宽度规范化——见 cjkfontnormalizer.cpp 顶部对现象/原因/做法的完整记录。
//
// 在第一次 applyStyleSheet()/构造 QFont 之前调用一次(main.cpp)：把中文字体复制
// 一份、只把 OS/2 表里的 usWidthClass 改成 Normal 再注册成本进程的应用字体，避免
// Qt 拿它当**回退字体**时按「请求宽度(100%) ÷ 字体自报宽度」做合成横向拉伸
// (压缩体中文字体会被拉宽，比如未来荧黑 Compressed 是 62.5%，就会被拉宽 1.6 倍)。
//
// 处理两款：**内置的那款总是处理**（它固定接在回退链里当兜底，见
// theme.cpp 的 applyFontFamilyOverride()），用户自己选的那款（如果本机确实还装着）
// 也处理，而且晚注册——同族名时晚注册的赢，让用户的选择优先。
//
// 内置字体直接从 qrc 读字节（不落盘），用户装的按族名问 fontconfig 要文件路径
// （fontconfig 对不存在的族名会返回"最接近的"一款，所以要确认匹配到的真的是这个族）。
// 两者都走 addApplicationFontFromData()——副本只存在内存里，不在缓存目录里落一份
// 8MB 的文件。
//
// **Windows 上还要多做一步**：DirectWrite 除了 OS/2 还会从名字里的 "Compressed" 推断窄体，
// 所以副本在 Windows 上还会把 name 表里的这个词删掉(族名/样式名/PostScript 名)。
// Linux 行为不变。实测数据见 cjkfontnormalizer.cpp 文件头。
//
// 不需要(字体自己就声明 Normal)、或者做不到(定位不到字体文件、字体是字体集合
// ttc/网页字体 woff)时安静地什么都不做，行为退回改动之前。内置中文字体定位不到的话
// 会退回内置那款，不会因此出问题。
#include <QByteArray>

namespace theme {

void normalizeCjkFontWidth();

#ifdef Q_OS_WIN
// Windows 专用：内置中文字体规范化之后的完整数据(OS/2 宽度改成 Normal + name 表去掉
// "Compressed")。theme::registerBundledFonts() 在 Windows 上直接注册这一份、**不注册
// 原版**(原因见那边的注释)。资源读不出、没有 OS/2 表时返回空，调用方退回注册原版。
QByteArray normalizedBundledCjkFontData();
#endif

} // namespace theme
