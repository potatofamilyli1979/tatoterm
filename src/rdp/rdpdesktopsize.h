#pragma once

#include <QSize>
#include <QString>
#include <QStringList>

// RDP 请求给服务端的桌面尺寸（rdpworker.cpp 里塞进 FreeRDP_DesktopWidth/Height
// 的那个值）。
//
// **为什么值得单独一个文件**：这一项决定的正是"远程桌面的文字看起来多大"。
// 按物理像素请求、本机又按物理像素 1:1 画，在 2 倍缩放的屏幕上远程文字就只有
// 正常大小的一半（用户反馈过：Win7 + HiDPI，分辨率太高、字看不清）。这里把
// "设置值 + 主屏信息 → 请求尺寸"这一步抽成**纯函数**：它能被直接测，而设置页
// 与会话端共用同一个键名与同一套取值常量——两边各写一遍字面量的话，键名对不上
// 的后果是"设置项改了没反应"，不报错、也不容易发现。
namespace rdpdesktopsize
{

// QSettings 键（全局默认，跟色深/网络质量那几项同一个层级，不是每条连接单独配）。
inline constexpr char kSettingsKey[] = "remoteDesktop/rdpResolution";

// 取值：三种模式中的一种，固定尺寸写成 "宽x高"。
inline constexpr char kModeFollowLogical[] = "logical";
inline constexpr char kModeFollowPhysical[] = "physical";

// 固定尺寸的可选项（设置页下拉框与解析共用同一份，改这里就都改了）。
QStringList fixedSizeOptions();

// 把设置值算成要请求的像素尺寸。
//   logical  — 主屏**逻辑**尺寸：HiDPI 上文字大小正常（画面会被本机放大，略糊）
//   physical — 主屏**物理**尺寸（逻辑 × 缩放比）：1:1 最清晰，HiDPI 上文字偏小
//   "宽x高"  — 固定尺寸：想要"更大的字 / 更少的内容"时手动指定
//
// screenLogical 无效（拿不到屏幕）或取值不认识时回退 1280x800 / 逻辑尺寸；
// 固定值写得离谱（0、10 万这种）也会退到安全值，绝不把坏数值发给服务端。
QSize requestedSize(const QString &mode, const QSize &screenLogical, qreal devicePixelRatio);

} // namespace rdpdesktopsize
