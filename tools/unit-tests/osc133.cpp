// Shell 集成（OSC 133）解析：命令结束时把退出码从终端字节流里捞出来。
//
// 这部分很容易看起来"能跑"但实际不对：OSC 是终端转义序列，可能跟普通输出
// 混在一起、也可能分片到达；libvterm 把不认识的 OSC 通过 fallback 回调交出来，
// 我们在这里只认 `133;D`（命令结束 + 退出码），其它子命令（A/B/C）和陌生
// OSC 一律忽略。这个测试直接喂字节、断言信号，不依赖任何 shell。
//
// 跑法：
//   bash tools/build_against_app.sh tools/unit-tests/osc133.cpp /tmp/osc133
//   QT_QPA_PLATFORM=offscreen /tmp/osc133
#include <QApplication>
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

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    TermWidget term;
    term.startExternal(); // 不建 pty，只初始化 vterm

    int lastCode = -2;
    int count = 0;
    QObject::connect(&term, &TermWidget::shellCommandFinished, [&](int code) {
        lastCode = code;
        ++count;
    });

    // 1. 标准形式：D;<exit code>
    term.feedIncoming(QByteArrayLiteral("\x1b]133;D;7\x07"));
    check(count == 1 && lastCode == 7, QStringLiteral("D;7 解析出退出码 7"),
          QStringLiteral("count=%1 code=%2").arg(count).arg(lastCode));

    // 2. 不带退出码的 D：约定成 -1（未知），不能当成 0（成功）。
    term.feedIncoming(QByteArrayLiteral("\x1b]133;D\x07"));
    check(count == 2 && lastCode == -1, QStringLiteral("裸 D 解析成 -1"),
          QStringLiteral("count=%1 code=%2").arg(count).arg(lastCode));

    // 3. A/B/C 是协议里另外几个标记，这一版不消费，不能误发"命令结束"。
    term.feedIncoming(QByteArrayLiteral("\x1b]133;A\x07"));
    term.feedIncoming(QByteArrayLiteral("\x1b]133;B\x07"));
    term.feedIncoming(QByteArrayLiteral("\x1b]133;C\x07"));
    check(count == 2, QStringLiteral("A/B/C 不触发命令结束"), QString::number(count));

    // 4. 普通文本完全不受影响。
    term.feedIncoming(QByteArrayLiteral("hello world\r\n"));
    check(count == 2, QStringLiteral("普通输出不触发信号"));

    // 5. 转义序列被拆成两次 write（网络分片）也要能拼起来。
    term.feedIncoming(QByteArrayLiteral("\x1b]133;D;"));
    check(count == 2, QStringLiteral("半截 OSC 不会提前触发"));
    term.feedIncoming(QByteArrayLiteral("3\x07"));
    check(count == 3 && lastCode == 3, QStringLiteral("分片到达仍能解析出退出码 3"),
          QStringLiteral("count=%1 code=%2").arg(count).arg(lastCode));

    // 6. 陌生 OSC（标题）不能被当成命令结束。
    term.feedIncoming(QByteArrayLiteral("\x1b]0;some title\x07"));
    check(count == 3, QStringLiteral("标题 OSC 不影响命令结束计数"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
