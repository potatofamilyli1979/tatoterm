#pragma once

// 中文字体宽度规范化——见 cjkfontnormalizer.cpp 顶部对现象/原因/做法的完整记录。
//
// 在第一次 applyStyleSheet()/构造 QFont 之前调用一次(main.cpp)：把"设置-外观·
// 中文字体"里选中的那款字体复制一份、只把 OS/2 表里的 usWidthClass 改成
// Normal 再注册成本进程的应用字体，避免 Qt 拿它当**回退字体**时按
// 「请求宽度(100%) ÷ 字体自报宽度」做合成横向拉伸(压缩体中文字体会被拉宽，
// 比如未来荧黑 Compressed 是 62.5%，就会被拉宽 1.6 倍)。
//
// 不需要(字体自己就声明 Normal)、或者做不到(定位不到字体文件、字体是字体集合
// ttc/网页字体 woff)时安静地什么都不做，行为退回改动之前。
namespace theme {

void normalizeCjkFontWidth();

} // namespace theme
