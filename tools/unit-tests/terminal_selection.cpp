// TermWidget 选区复制：自动换行显示的一行，复制出去必须还是**一行**。
//
// 用户反馈：选一条长到要折行的输出，复制/中键粘贴之后看起来变成了两行，但按
// Home 又回到行首——因为折行处被拼进了真换行(\n)，shell 的输入缓冲区里就多了
// 一行。根因在 selectedText() 无条件按"屏幕行"拼 '\n'。
//
// 这里用 debugSelectionText() 直接断言"选区会复制出什么"：不经过剪贴板，
// 也不依赖窗口系统。编译方式见 tools/unit-tests/README.md。
#include <QApplication>
#include <QByteArray>
#include <QString>
#include <cstdio>

#include "terminal/experimental/termwidget.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++g_failures;
}

static void checkText(const QString &got, const QString &want, const QString &what)
{
    check(got == want, what);
    if (got != want) {
        std::printf("      期望: %s\n", qPrintable(QString(want).replace(QLatin1Char('\n'), QStringLiteral("\\n"))));
        std::printf("      实际: %s\n", qPrintable(QString(got).replace(QLatin1Char('\n'), QStringLiteral("\\n"))));
    }
}

static TermWidget *makeWidget(int cols = 40, int rows = 10)
{
    auto *w = new TermWidget;
    w->resize(900, 400);
    // initVterm() 只在 start()/startExternal() 里做；测试不建 pty，走外部流
    // 模式（跟 snapshot_test.cpp 里"主人"那端的造法一样）。
    w->startExternal();
    w->setFixedGrid(cols, rows);
    return w;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    // 1) 一条 60 字符的长行，在 40 列的屏幕上折成两行。整段选出来必须还是
    //    60 个字符、没有换行。
    {
        TermWidget *w = makeWidget();
        QString longLine;
        for (int i = 0; i < 6; ++i)
            longLine += QStringLiteral("0123456789");
        w->feedIncoming(longLine.toUtf8());
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 19}), longLine,
                  QStringLiteral("折行的一行：复制出来没有换行"));
        delete w;
    }

    // 2) 两条真正的独立行，换行要保留。
    {
        TermWidget *w = makeWidget();
        // 真实终端里的换行是 CRLF：单独的 LF 只下移一行、不回列首。
        w->feedIncoming(QByteArrayLiteral("hello\r\nworld"));
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 4}), QStringLiteral("hello\nworld"),
                  QStringLiteral("两行独立内容：换行保留"));
        delete w;
    }

    // 3) 正好占满一行(40 列)再换行：这不是折行，换行必须保留——只按"上一行满
    //    了"来判断折行的话这里会误判。
    {
        TermWidget *w = makeWidget();
        QString full = QStringLiteral("abcdefghij") + QStringLiteral("abcdefghij") +
                       QStringLiteral("abcdefghij") + QStringLiteral("abcdefghij");
        w->feedIncoming((full + QStringLiteral("\r\nnext")).toUtf8());
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 3}), full + QStringLiteral("\nnext"),
                  QStringLiteral("满 40 列后按回车：换行保留"));
        delete w;
    }

    // 4) 折行端点处的真实空白不能被裁掉：40 列的那一行是 38 个 x + 2 个空格，
    //    后面接着 y。中间那两个空格属于原文。
    {
        TermWidget *w = makeWidget();
        const QString text = QString(38, QLatin1Char('x')) + QStringLiteral("  ") +
                             QString(10, QLatin1Char('y'));
        w->feedIncoming(text.toUtf8());
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 9}), text,
                  QStringLiteral("折行处的空格保留"));
        delete w;
    }

    // 5) 宽字符跨不过行尾：libvterm 在本行最后一格留一个空白占位，那不是原文
    //    内容，不能多复制出一个空格。
    {
        TermWidget *w = makeWidget();
        const QString text = QString(39, QLatin1Char('a')) + QStringLiteral("中") +
                             QString(5, QLatin1Char('b'));
        w->feedIncoming(text.toUtf8());
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 6}), text,
                  QStringLiteral("宽字符折行：不多个占位空格"));
        delete w;
    }

    // 6) 中文整行折行(20 个宽字符正好 40 列)：同样不写换行。
    {
        TermWidget *w = makeWidget();
        QString text;
        for (int i = 0; i < 25; ++i)
            text += QStringLiteral("中");
        w->feedIncoming(text.toUtf8());
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 9}), text,
                  QStringLiteral("中文折行：没有换行"));
        delete w;
    }

    // 7) 反过来验一次"真的换行"：第一行没占满就回车，仍然必须是两行。
    //    (顺带固定另一条既有行为：逻辑行**结尾**的空白会被裁掉——粘贴时那些
    //    尾随空格没有意义，和 QTermWidget 时代的做法一致。)
    {
        TermWidget *w = makeWidget();
        w->feedIncoming(QByteArrayLiteral("first half\r\nsecond half"));
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 10}),
                  QStringLiteral("first half\nsecond half"),
                  QStringLiteral("真回车(没占满也分行)：换行保留"));
        delete w;
    }

    // 8) 逻辑行结尾的尾随空白被裁掉，不被误当成内容。
    {
        TermWidget *w = makeWidget();
        w->feedIncoming(QByteArrayLiteral("text   \r\nnext"));
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 3}), QStringLiteral("text\nnext"),
                  QStringLiteral("逻辑行尾的空白被裁掉"));
        delete w;
    }

    // 9) 回滚缓冲区里的折行：滚出屏幕的历史行也要带着"自动换行"标记，
    //    否则往上翻历史复制长命令时又会多出换行。这里 4 行的小网格，折行那
    //    两行滚进历史，再滚到顶把它们选出来。
    {
        TermWidget *w = makeWidget(40, 4);
        QString longLine;
        for (int i = 0; i < 6; ++i)
            longLine += QStringLiteral("0123456789");
        w->feedIncoming((longLine + QStringLiteral("\r\ntail\r\n\r\n\r\n")).toUtf8());
        // 私有槽，按名字调——测试里模拟"滚到最上面"最省事的办法。
        QMetaObject::invokeMethod(w, "handleScrollBarValueChanged", Q_ARG(int, 3));
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{1, 19}), longLine,
                  QStringLiteral("回滚缓冲区里的折行：同样没有换行"));
        checkText(w->debugSelectionText(VTermPos{0, 0}, VTermPos{2, 3}),
                  longLine + QStringLiteral("\ntail"), QStringLiteral("历史行之后才是真换行"));
        delete w;
    }

    std::printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
