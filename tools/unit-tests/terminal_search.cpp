// 终端内查找（Ctrl+F）：回滚缓冲区 + 当前屏幕的文本搜索、匹配高亮与跳转。
//
// TermWidget 只负责"找 + 选中 + 滚到可见"，UI 浮动条在 TerminalSessionBase。
// 这里直接喂字节、调 findText()，用剪贴板验证当前选中内容——不依赖窗口/键盘。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/terminal_search.cpp /tmp/terminal_search
//   QT_QPA_PLATFORM=offscreen /tmp/terminal_search
#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <cstdio>

#include "terminal/experimental/termwidget.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static QString selectedText(TermWidget &term)
{
    QGuiApplication::clipboard()->clear();
    term.copySelection();
    return QGuiApplication::clipboard()->text();
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    TermWidget term;
    term.resize(800, 400);
    term.startExternal();
    term.feedIncoming(QByteArrayLiteral("alpha beta\r\ngamma alpha\r\n"));

    // 屏幕内的下一处/上一处，大小写不敏感由 findText 内部处理。
    check(term.findText(QStringLiteral("alpha"), true), QStringLiteral("找到第一处"));
    check(selectedText(term) == QStringLiteral("alpha"), QStringLiteral("选中第一处"),
          selectedText(term));
    check(term.findText(QStringLiteral("alpha"), true), QStringLiteral("找到第二处"));
    check(selectedText(term) == QStringLiteral("alpha"), QStringLiteral("选中第二处"),
          selectedText(term));
    check(term.findText(QStringLiteral("alpha"), false), QStringLiteral("回到第一处"));
    check(!term.findText(QStringLiteral("nope"), true), QStringLiteral("找不到时返回 false"));

    // 回滚缓冲区：写入足够多的行，让 line0 进入 scrollback 后再搜。
    for (int i = 0; i < 60; ++i)
        term.feedIncoming(QStringLiteral("line%1\r\n").arg(i).toUtf8());
    check(term.findText(QStringLiteral("line0"), true), QStringLiteral("回滚区里的行也能找到"));
    check(selectedText(term) == QStringLiteral("line0"), QStringLiteral("回滚区匹配被选中"),
          selectedText(term));

    // 终端内容一变（新输出），搜索高亮必须失效，否则高亮框会留在新内容上。
    check(term.findText(QStringLiteral("line10"), true), QStringLiteral("再次查找用于验证清除"));
    check(!selectedText(term).isEmpty(), QStringLiteral("清除前有高亮"));
    term.feedIncoming(QByteArrayLiteral("new output\r\n"));
    check(selectedText(term).isEmpty(), QStringLiteral("新输出进来后搜索高亮被清掉"));

    term.clearSearchSelection();
    check(selectedText(term).isEmpty(), QStringLiteral("清除搜索后无选区"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
