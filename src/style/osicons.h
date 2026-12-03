#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

// 主机列表「系统」列那枚 16px 图标：SSH/本地是**发行版**图标，RDP/VNC/SPICE
// 是**协议**图标（这三个协议拿不到 OS，图标只表示连接类型，见
// core/remoteidentity.h）。资源来源：发行版来自 simple-icons（CC0，见
// assets/icons/os/README.md），协议图标是本仓库自己画的线框图标。
//
// **只当蒙版用**：SVG 本身是单色的，颜色由调用方给（现在传
// theme::textAlpha(70)），跟图标栏那套 tintedRailIcon() 是同一个做法。好处是
// 深浅色主题都不用换资源，也不会在浅色列表里突然出现一排高饱和的品牌色。
namespace osicons
{
// os-release ID → 资源路径；未知 ID 落到通用 Linux 图标（:/icons/os/linux.svg）。
QString resourceForOsId(const QString &osId);

// 按 size 逻辑像素、color 着色，带 dpr 1/2/3 三档位图（跟 tintedRailIcon 一致）。
// 结果有缓存，可以每行都调。
QIcon forOsId(const QString &osId, const QColor &color, int size);

// 协议码（SessionView::protocolCode()："RDP"/"VNC"/"SPICE"）→ 图标。
// 未知协议返回空图标，调用方不画即可。
QIcon forProtocolCode(const QString &protocolCode, const QColor &color, int size);

// 通用着色：把任意一张单色 SVG 资源按 color 着色（菜单里的连接/编辑/删除
// 图标用）。跟上面两个共用同一套渲染/缓存，深浅色切换会自动重算。
QIcon tintedResource(const QString &resourcePath, const QColor &color, int size);
} // namespace osicons
