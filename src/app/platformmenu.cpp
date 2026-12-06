#include "app/platformmenu.h"

#include <QCoreApplication>

namespace platformmenu
{
namespace
{
QString tr(const char *text)
{
    return QCoreApplication::translate("PlatformMenu", text);
}
} // namespace

QVector<Menu> macMenus()
{
    // 应用菜单的文本由 Qt/macOS 决定，这里 title 留空。
    Menu app;
    app.actions = {
        {QStringLiteral("app.about"), tr("关于 TatoTerm"), QKeySequence(), QStringLiteral("about")},
        {QStringLiteral("app.preferences"), tr("设置…"), QKeySequence(QKeySequence::Preferences),
         QStringLiteral("preferences")},
        {QStringLiteral("app.quit"), tr("退出 TatoTerm"), QKeySequence(QKeySequence::Quit),
         QStringLiteral("quit")},
    };

    Menu file;
    file.title = tr("文件");
    file.actions = {
        {QStringLiteral("file.newLocalTerminal"), tr("新建本地终端"), QKeySequence(), QString()},
        {QStringLiteral("file.closeTab"), tr("关闭当前标签页"), QKeySequence(), QString()},
    };

    Menu view;
    view.title = tr("显示");
    view.actions = {
        {QStringLiteral("view.commandPalette"), tr("命令面板…"), QKeySequence(), QString()},
        {QStringLiteral("view.fullscreen"), tr("切换全屏"), QKeySequence(), QString()},
    };

    Menu window;
    window.title = tr("窗口");
    window.actions = {
        {QStringLiteral("window.minimize"), tr("最小化"), QKeySequence(), QString()},
        {QStringLiteral("window.zoom"), tr("缩放"), QKeySequence(), QString()},
    };
    return {app, file, view, window};
}
} // namespace platformmenu
