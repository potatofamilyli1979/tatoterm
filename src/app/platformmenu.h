#pragma once

#include <QKeySequence>
#include <QString>
#include <QVector>

// macOS 原生菜单栏的动作清单（P2-5）。实际 QMenuBar 只在 Q_OS_MACOS 下创建，
// 这份清单本身不依赖平台，单测可以校验 id/角色/顺序，避免 mac 分支写错。
namespace platformmenu
{

struct Action
{
    QString id;       // app.about / app.preferences / app.quit / file.newLocalTerminal ...
    QString text;     // 已翻译
    QKeySequence shortcut; // 空 = 不显示快捷键（现有 QShortcut 仍能用）
    QString role;     // "about"/"preferences"/"quit"/空
};

struct Menu
{
    QString title;
    QVector<Action> actions;
};

// 返回标题为空的第一个菜单（macOS 应用菜单），以及 File/View/Window 菜单。
QVector<Menu> macMenus();

} // namespace platformmenu
