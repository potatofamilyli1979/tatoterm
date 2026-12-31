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

// 把设置值算成连接时要请求的像素尺寸。
//   logical  — 基准的**逻辑**尺寸：HiDPI 上文字大小正常（画面会被本机放大，略糊）
//   physical — 基准的**物理**尺寸（逻辑 × 缩放比）：1:1 最清晰，HiDPI 上文字偏小
//   "宽x高"  — 固定尺寸：想要"更大的字 / 更少的内容"时手动指定
//
// 基准尺寸由调用方给：RdpSession 传 **RDP 显示区域**尺寸（窗口模式 = 窗口内
// 画面区域，全屏 = 所在屏幕），拿不到时才退回屏幕尺寸。
//
// screenLogical 无效（拿不到屏幕）或取值不认识时回退 1280x800 / 逻辑尺寸；
// 固定值写得离谱（0、10 万这种）也会退到安全值，绝不把坏数值发给服务端。
QSize requestedSize(const QString &mode, const QSize &screenLogical, qreal devicePixelRatio);

// 窗口缩放/全屏时应该向服务端请求的桌面尺寸。
//
//   size          — 要请求的桌面尺寸（像素）
//   scaleFactor   — 随 Display Control 一起发送的 DesktopScaleFactor（百分比）
//   needsReconnect— 服务端没有 Display Control（Win7/2008 R2 等）时为 true：
//                   动态改不了分辨率，只能断开重连、把 size 当初始桌面尺寸带过去
//   valid         — 固定尺寸模式、或窗口尺寸无效时为 false（不要发请求）
struct DynamicRequest
{
    QSize size;
    int scaleFactor = 100;
    bool needsReconnect = false;
    bool valid = false;
};

// 计算"跟随窗口"的动态请求（mode 只看 logical / physical）。
//   displayControlAvailable — 本次连接的服务端是否建立了 Display Control 通道。
//       支持（Win8.1+）：logical 模式请求物理像素 + DPI 缩放（1:1 清晰且字号正常）；
//                        physical 模式请求物理像素、缩放 100%（真正的 1:1）。
//       不支持（Win7 等）：logical 模式请求逻辑像素（字号正常，本机放大）；physical
//                        模式请求物理像素。两者都需要重连才能生效。
DynamicRequest dynamicRequest(const QString &mode, const QSize &viewLogical,
                              qreal devicePixelRatio, bool displayControlAvailable);

} // namespace rdpdesktopsize
