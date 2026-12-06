// 片段插入终端的行为（P1-3）：整段走 bracketed paste、**不自动执行**。
//
// 不连 shell、不用 sshd：TermWidget 起外部字节流模式，把 insertText() 产生的
// 出向字节收下来看——里面必须有 bracketed paste 的起止标记、多行内容原样
// 保留（换行是 paste 负载的一部分），但**不能有回车（0x0D）**，否则 shell
// 会把片段当成"逐行执行"。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/terminal_snippet_insert.cpp /tmp/terminal_snippet_insert
//   QT_QPA_PLATFORM=offscreen /tmp/terminal_snippet_insert
#include <QApplication>
#include <QByteArray>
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
    term.resize(800, 600);
    term.startExternal();

    QByteArray out;
    QObject::connect(&term, &TermWidget::outgoingData, [&out](const QByteArray &data) { out += data; });

    // 真实会话里 bracketed paste 是 shell 打开的（readline 发 `\x1b[?2004h`）。
    // 这里先喂一遍，否则 libvterm 的 start_paste() 不会发 200~ 标记。
    term.feedIncoming(QByteArrayLiteral("\x1b[?2004h"));

    // 多行片段：内容完整、有 bracketed paste 起止、没有回车。
    out.clear();
    term.insertText(QStringLiteral("echo SNIPPET_A\necho SNIPPET_B\n"));
    check(out.contains("echo SNIPPET_A\necho SNIPPET_B"), QStringLiteral("多行内容原样送进输入行"),
          QString::fromUtf8(out));
    check(out.contains("\x1b[200~") && out.contains("\x1b[201~"),
          QStringLiteral("整段包在 bracketed paste 里"));
    check(!out.contains('\r'), QStringLiteral("没有回车，不会自动执行"));
    check(!out.endsWith("\n\x1b[201~"), QStringLiteral("末尾换行被裁掉"));

    // 单行片段：同样不发回车。
    out.clear();
    term.insertText(QStringLiteral("uptime"));
    check(out.contains("uptime") && !out.contains('\r') && !out.contains('\n'),
          QStringLiteral("单行片段只进输入行、不执行"));

    // 只有空白的内容直接忽略（不产生一次空 paste）。
    out.clear();
    term.insertText(QStringLiteral(" \n\n"));
    check(out.isEmpty(), QStringLiteral("纯空白不产生输出"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
