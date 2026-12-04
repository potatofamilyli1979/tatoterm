// 终端里的可点击链接：URL / host:port / file:line 的识别与激活。
//
// 通过给 TermWidget 发鼠标移动事件检查悬停（光标变手型、tooltip），再发
// Ctrl+单击检查 linkActivated 的目标和类型。kind: 0=URL，1=host:port，
// 2=file:line。会话层收到 URL 打开浏览器，其余复制到剪贴板。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/terminal_links.cpp /tmp/terminal_links
//   QT_QPA_PLATFORM=offscreen /tmp/terminal_links
#include <QApplication>
#include <QMouseEvent>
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
    term.resize(900, 400);
    term.startExternal();
    term.feedIncoming(QByteArrayLiteral("https://example.com 127.0.0.1:8080 src/main.cpp:12\r\n"));
    term.show();
    QCoreApplication::processEvents();

    QString target;
    int kind = -1;
    QObject::connect(&term, &TermWidget::linkActivated, [&](const QString &t, int k) {
        target = t;
        kind = k;
    });

    auto hoverAndClick = [&](int x, QString *hoverText) {
        target.clear();
        kind = -1;
        QMouseEvent move(QEvent::MouseMove, QPointF(x, 6), QPointF(x, 6), Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
        QApplication::sendEvent(&term, &move);
        *hoverText = term.toolTip();
        QMouseEvent click(QEvent::MouseButtonPress, QPointF(x, 6), QPointF(x, 6), Qt::LeftButton,
                          Qt::LeftButton, Qt::ControlModifier);
        QApplication::sendEvent(&term, &click);
    };

    QString tooltip;
    hoverAndClick(30, &tooltip);
    check(term.cursor().shape() == Qt::PointingHandCursor, QStringLiteral("URL 悬停变手型"));
    check(!tooltip.isEmpty(), QStringLiteral("URL 有悬停提示"));
    check(target == QStringLiteral("https://example.com") && kind == 0, QStringLiteral("URL 激活"),
          target);

    hoverAndClick(190, &tooltip);
    check(target == QStringLiteral("127.0.0.1:8080") && kind == 1, QStringLiteral("host:port 激活"),
          target);

    hoverAndClick(325, &tooltip);
    check(target == QStringLiteral("src/main.cpp:12") && kind == 2, QStringLiteral("file:line 激活"),
          target);

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
