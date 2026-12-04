// 会话布局快照（P0-6）：tab 顺序/侧栏/当前 tab/窗口几何的 JSON 往返。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/session_layout.cpp /tmp/session_layout
//   QT_QPA_PLATFORM=offscreen /tmp/session_layout
#include <QCoreApplication>
#include <cstdio>

#include "app/sessionlayout.h"

static int g_failures = 0;
static void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok) ++g_failures;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    SessionLayout layout;
    layout.tabs.append({0, false});
    layout.tabs.append({42, true});
    layout.activeIndex = 1;
    layout.geometry = QByteArrayLiteral("dummy-geometry");
    layout.maximized = true;

    bool ok = false;
    const SessionLayout restored = SessionLayout::fromJson(layout.toJson(), &ok);
    check(ok, QStringLiteral("JSON 可解析"));
    check(restored.tabs.size() == 2, QStringLiteral("tab 数量"));
    check(restored.tabs.at(0).profileId == 0 && !restored.tabs.at(0).sidePanel,
          QStringLiteral("本地终端 + 侧栏关闭"));
    check(restored.tabs.at(1).profileId == 42 && restored.tabs.at(1).sidePanel,
          QStringLiteral("SSH + 侧栏打开"));
    check(restored.activeIndex == 1, QStringLiteral("当前 tab"));
    check(restored.geometry == layout.geometry, QStringLiteral("窗口几何"));
    check(restored.maximized, QStringLiteral("最大化状态"));

    bool badOk = true;
    const SessionLayout bad = SessionLayout::fromJson(QByteArrayLiteral("not json"), &badOk);
    check(!badOk && bad.tabs.isEmpty(), QStringLiteral("坏数据不崩溃"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
