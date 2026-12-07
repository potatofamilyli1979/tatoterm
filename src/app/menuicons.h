#pragma once

#include <QIcon>
#include <QString>

class QAction;
class QMenu;

// 菜单图标的统一入口（P2 UX 约定：所有 QMenu 的 QAction 都要带图标）。
//
// QSS 不能给 QAction/QMenu 的图标换色，SVG 本身又是固定颜色；这里把 SVG
// 当蒙版用，按当前主题生成 Normal/Selected 两套 pixmap：
//   - 浅色/深色：普通态正文色，选中态浅色（选择背景是 accent 蓝）；
//   - 高对比度：普通态白色，选中态黑色（选择背景是黄色）。
// 菜单是每次打开现建的，调用方不需要自己监听主题变化；常驻菜单
// （例如左侧栏工具菜单）需要自己重建一次图标。
namespace menuicons
{
QIcon icon(const QString &resourcePath, int logicalSize = 16);
void setActionIcon(QAction *action, const QString &resourcePath, int logicalSize = 16);
void setMenuIcon(QMenu *menu, const QString &resourcePath, int logicalSize = 16);
} // namespace menuicons
