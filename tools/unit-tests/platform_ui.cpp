// 平台补齐（P2-5）里能在 Linux 上验证的纯逻辑：
//   - macOS LaunchAgent plist 内容/转义/程序参数；
//   - 快捷键展示文本（macOS 用 NativeText/⌘，Linux 用 Ctrl）。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/platform_ui.cpp /tmp/platform_ui
//   QT_QPA_PLATFORM=offscreen /tmp/platform_ui
#include <QApplication>
#include <QKeySequence>
#include <QXmlStreamReader>
#include <cstdio>

#include "app/autostart.h"
#include "app/platformmenu.h"
#include "app/shortcutdisplay.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    const QString plist = autostart::macLaunchAgentContents(
        QStringLiteral("/Applications/Tato & Term.app/Contents/MacOS/tatoterm"));
    check(plist.contains(QStringLiteral("com.tatoterm.app")) && plist.contains(QStringLiteral("RunAtLoad")),
          QStringLiteral("LaunchAgent Label/RunAtLoad"));
    check(plist.contains(QStringLiteral("--tray")), QStringLiteral("LaunchAgent 带 --tray"));
    check(plist.contains(QStringLiteral("Tato &amp; Term")), QStringLiteral("路径 XML 转义"));
    QXmlStreamReader xml(plist);
    while (!xml.atEnd())
        xml.readNext();
    check(!xml.hasError(), QStringLiteral("plist XML 合法"), xml.errorString());

    const QString ctrlK = shortcutDisplayText(QKeySequence(Qt::CTRL | Qt::Key_K));
    check(!ctrlK.isEmpty() && ctrlK.contains(QStringLiteral("K")), QStringLiteral("Ctrl+K 展示文本"),
          ctrlK);
#ifndef Q_OS_MACOS
    check(ctrlK.contains(QStringLiteral("Ctrl")), QStringLiteral("Linux/Windows 显示 Ctrl"), ctrlK);
    check(tabSwitchShortcutText() == QStringLiteral("Ctrl+1…8"), QStringLiteral("tab 快捷键展示"));
#else
    check(ctrlK.contains(QStringLiteral("⌘")), QStringLiteral("macOS 显示 ⌘"), ctrlK);
    check(tabSwitchShortcutText().startsWith(QStringLiteral("⌘")), QStringLiteral("macOS tab 展示"));
#endif
    check(shortcutDisplayText(QKeySequence()) == QStringLiteral("未绑定"),
          QStringLiteral("空绑定显示未绑定"));

    const QVector<platformmenu::Menu> menus = platformmenu::macMenus();
    check(menus.size() == 4 && menus.first().title.isEmpty(), QStringLiteral("macOS 菜单结构"),
          QString::number(menus.size()));
    bool about = false;
    bool prefs = false;
    bool quit = false;
    for (const platformmenu::Action &action : menus.first().actions) {
        about = about || action.role == QStringLiteral("about");
        prefs = prefs || action.role == QStringLiteral("preferences");
        quit = quit || action.role == QStringLiteral("quit");
    }
    check(about && prefs && quit, QStringLiteral("应用菜单 About/Preferences/Quit 角色"));
    QStringList ids;
    for (const platformmenu::Menu &menu : menus) {
        for (const platformmenu::Action &action : menu.actions)
            ids.append(action.id);
    }
    check(ids.contains(QStringLiteral("file.newLocalTerminal"))
              && ids.contains(QStringLiteral("view.commandPalette")),
          QStringLiteral("菜单动作覆盖新建终端/命令面板"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
