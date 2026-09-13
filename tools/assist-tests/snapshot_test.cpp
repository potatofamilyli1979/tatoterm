// TermWidget::snapshotAnsi() 的往返验证：A 里喂进去的画面，导出成 ANSI 快照后
// 喂给 B，两边屏幕必须一致。
//
// 为什么值得单独验：快照是"协助方中途加入时能看到主人那一屏"的唯一来源（见
// docs/REMOTE_ASSIST.md §13），而它是一坨手写的 ANSI 拼装——行尾不能多写换行
// （会把整屏顶上去一行）、宽字符第二格不能重复写、带背景色的空格不能被裁掉、
// 光标最后要落到对的地方。这些错都不会崩，只会让协助方看到一屏"差不多但就是
// 对不上"的东西，肉眼极难发现，所以用程序断言。
//
// 编译方式见 tools/assist-tests/README.md（build_against_app.sh）。
#include <QApplication>
#include <QByteArray>
#include <QString>
#include <cstdio>

#include "terminal/experimental/termwidget.h"

static int g_failures = 0;

// 打印时把 ESC 换成 \e：快照里全是 ANSI 转义，原样 printf 出去会真的被终端
// 解释（一屏被清掉、甚至切到备用屏幕），测试报告就看不见了。
static QByteArray esc(const QByteArray &raw)
{
    QByteArray out = raw;
    out.replace('\x1b', "\\e");
    return out;
}

static void check(bool ok, const QString &what)
{
    printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++g_failures;
}

// A：假装是主人那一端，网格固定 80x24。
static TermWidget *makeHost()
{
    auto *w = new TermWidget;
    w->resize(700, 400);
    w->startExternal();
    w->setFixedGrid(80, 24);
    return w;
}

// B：假装是协助方那一端，**窗口尺寸故意跟主人不一样**，网格靠 setFixedGrid()
// 对齐——正是真实场景里协助方要做的事（见 TermWidget::setFixedGrid()）。
static TermWidget *makeHelper(const QByteArray &snapshot)
{
    auto *w = new TermWidget;
    w->resize(1200, 800);
    w->startExternal();
    w->setFixedGrid(80, 24);
    w->feedIncoming(snapshot);
    return w;
}

static void compare(const QString &name, TermWidget *host, TermWidget *helper)
{
    const QString hostText = host->debugScreenText();
    const QString helperText = helper->debugScreenText();
    const bool ok = hostText == helperText;
    check(ok, name + QStringLiteral("：两边屏幕文本一致"));
    if (ok)
        return;
    printf("---- 主人 ----\n%s---- 协助方 ----\n%s----------------\n", qPrintable(hostText),
           qPrintable(helperText));
}

static void runCase(const QString &name, const QByteArray &feed, const QByteArray &expectInSnapshot = QByteArray())
{
    TermWidget *host = makeHost();
    host->feedIncoming(feed);
    const QByteArray snapshot = host->snapshotAnsi();
    TermWidget *helper = makeHelper(snapshot);
    compare(name, host, helper);
    if (!expectInSnapshot.isEmpty()) {
        check(snapshot.contains(expectInSnapshot),
              name + QStringLiteral("：快照里带上了 ") + QString::fromLatin1(esc(expectInSnapshot)));
    }
    delete host;
    delete helper;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    // 1) 普通文本：提示符 + 多行输出 + 空行。行尾的换行/裁切逻辑错了这里就会
    //    整体错位。
    runCase(QStringLiteral("普通文本"),
            QByteArrayLiteral("user@host:~$ ls -l\n"
                              "total 12\n"
                              "drwxr-xr-x  2 user user 4096 Jan  1 10:00 docs\n"
                              "\n"
                              "-rw-r--r--  1 user user  128 Jan  1 09:00 hello.txt\n"
                              "user@host:~$ "));

    // 2) 颜色与粗体：快照要用**原始颜色标记**（31 / 1;32 这种）而不是解析后的
    //    RGB，协助方那边才会用他自己的配色——写死 RGB 的话，快照里的旧内容与
    //    随后流过来的新内容会显示成两种不同的绿。
    runCase(QStringLiteral("颜色"),
            QByteArrayLiteral("\x1b[31merror:\x1b[0m something failed\n"
                              "\x1b[1;32mok\x1b[0m all good\n"),
            QByteArrayLiteral("\x1b[0;31merror:"));

    // 3) 宽字符（CJK）：宽字符占两格，它的第二格是 libvterm 的哨兵值，重复写
    //    会变成乱码方块、不写又会整体左移一格。ls 那种按显示宽度排好的多列
    //    输出最容易暴露这个问题。
    runCase(QStringLiteral("中文宽字符"),
            QByteArrayLiteral("文件1.txt  目录2/  说明3.md\n"
                              "中文测试：终端共享\n"));

    // 4) 带背景色的空格**不能被裁掉**：vim/htop 的状态栏、ls 的整行高亮都是
    //    "空格 + 背景色"，当空白裁掉就会整条状态栏消失。
    runCase(QStringLiteral("背景色空格"),
            QByteArrayLiteral("\x1b[44m    STATUS: OK    \x1b[0m\n"
                              "normal line\n"),
            QByteArrayLiteral("\x1b[0;44m"));

    // 5) 满屏：最后一行绝对不能写换行——写了就滚屏，整屏上移一行。喂 30 行
    //    到一个 24 行的屏幕，两边都应该停在同样的最后 24 行。
    QByteArray full;
    for (int i = 1; i <= 30; ++i)
        full += QStringLiteral("line %1\n").arg(i).toUtf8();
    runCase(QStringLiteral("满屏滚屏"), full);

    // 6) 备用屏幕（vim 场景）：主人正在全屏应用里时，快照得把协助方也切到备用
    //    屏幕，不然 vim 的画面会涂在协助方的普通屏幕上，退出 vim 后一屏看不懂
    //    的东西。
    runCase(QStringLiteral("备用屏幕"),
            QByteArrayLiteral("\x1b[?1049h\x1b[H\x1b[2J~ vim 窗口~\n~\n:q!\n"),
            QByteArrayLiteral("\x1b[?1049h"));

    // 7) 重连补屏：协助方手里还留着上一次的画面（可能是错的/过期的），补屏必须
    //    把它清掉，而不是叠在上面。
    {
        TermWidget *host = makeHost();
        host->feedIncoming(QByteArrayLiteral("current screen\n"));
        TermWidget *helper = makeHelper(QByteArrayLiteral("stale garbage\nline2\n"));
        helper->feedIncoming(host->snapshotAnsi());
        compare(QStringLiteral("重连补屏"), host, helper);
        delete host;
        delete helper;
    }

    // 8) 光标位置：协助方接下来要在这个光标处继续看到输出（主人那边每敲一个键
    //    都会重画光标），位置不对的话下一步两边就错开了。
    {
        TermWidget *host = makeHost();
        host->feedIncoming(QByteArrayLiteral("abc"));
        const QByteArray snapshot = host->snapshotAnsi();
        check(snapshot.endsWith(QByteArrayLiteral("\x1b[0m\x1b[1;4H")),
              QStringLiteral("光标位置：单行之后定位到第 1 行第 4 列（实际 %1）")
                  .arg(QString::fromLatin1(esc(snapshot.right(24)))));

        // 裸 LF（没有 CR）**不回到行首**，这正是真实 shell 输出里常见的那种：
        // 光标下移一格、列不变。快照必须把这件同样的事复现出来，不能"顺手"
        // 把它当成回车换行——不然协助方看到的光标位置跟主人差一截。
        host->feedIncoming(QByteArrayLiteral("\nline two\nxy"));
        const QByteArray snapshot2 = host->snapshotAnsi();
        check(snapshot2.endsWith(QByteArrayLiteral("\x1b[0m\x1b[3;14H")),
              QStringLiteral("光标位置：裸 LF 保留列位置，落在第 3 行第 14 列（实际 %1）")
                  .arg(QString::fromLatin1(esc(snapshot2.right(24)))));
        compare(QStringLiteral("光标位置"), host, makeHelper(snapshot2));

        // 换一种写法：CR LF 回到行首，光标落在第 3 行第 3 列。
        TermWidget *host2 = makeHost();
        host2->feedIncoming(QByteArrayLiteral("abc\r\nline two\r\nxy"));
        const QByteArray snapshot3 = host2->snapshotAnsi();
        check(snapshot3.endsWith(QByteArrayLiteral("\x1b[0m\x1b[3;3H")),
              QStringLiteral("光标位置：CR LF 回到行首，落在第 3 行第 3 列（实际 %1）")
                  .arg(QString::fromLatin1(esc(snapshot3.right(24)))));
        compare(QStringLiteral("光标位置(CRLF)"), host2, makeHelper(snapshot3));
        delete host;
        delete host2;
    }

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
