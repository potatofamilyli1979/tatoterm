// 自动化验证用的入口，不是产品代码——起一个 TermWidget 连 /bin/bash，用
// QTest 合成按键敲一条能唯一识别的命令，等输出出现后既截图(人工/离屏都能
// 看)又程序化比对 debugScreenText() 里有没有出现预期内容，两条证据都要有
// 才算数，不是"看起来跑起来了"就算过。
//
// 这一版追加验证两个真实报告过的 bug 是否修好：
// 1. Tab 补全——焦点被 Qt 的 tab-focus-traversal 吞掉，keyPressEvent() 根本
//    收不到 Tab 键，敲 Tab 补全文件名不起作用(见 focusNextPrevChild() 覆写)。
// 2. 大段输出的渲染性能——之前逐格 drawText()/setFont() 导致 history 这类
//    输出实测比 QTermWidget 慢了近 10 倍(200ms vs ~2s)，改成按格式合并成
//    "run"一次性画之后应该明显收窄。这里跑一条会瞬间产生几千行输出的命令
//    (seq)，测从发出命令到输出完整出现在解析后的屏幕状态之间的墙钟时间——
//    这是端到端时间(含 shell 本身执行 seq 的时间，不是纯渲染耗时)，但
//    shell 端执行 `seq 1 3000` 本身通常在几十毫秒量级，绝大部分耗时应该来自
//    渲染管线，能大致反映改善的量级。
#include <QApplication>
#include <QTest>
#include <QTimer>
#include <QDebug>
#include <QFile>
#include <QDir>
#include <QElapsedTimer>

#include "termwidget.h"

namespace
{
const QString kMarker = QStringLiteral("QTVT_POC_MARKER_42");
const QString kDoneMarker = QStringLiteral("QTVT_POC_BULK_DONE");
const QString kCompletionFileStem = QStringLiteral("qtvt_poc_completion_target");
int exitCode = 1;

bool g_basicOk = false;
bool g_tabOk = false;
bool g_perfOk = false;
qint64 g_bulkElapsedMs = -1;
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // 给 Tab 补全测试准备一个"唯一前缀能无歧义补全"的临时文件。
    const QString tmpDir = QDir::tempPath() + QStringLiteral("/qtvt_poc_tab_test");
    QDir().mkpath(tmpDir);
    const QString targetFile = tmpDir + QStringLiteral("/") + kCompletionFileStem + QStringLiteral(".txt");
    QFile f(targetFile);
    f.open(QIODevice::WriteOnly);
    f.close();

    auto *term = new TermWidget();
    term->resize(800, 500);
    term->show();
    if (!term->start(QStringLiteral("/bin/bash"))) {
        qWarning() << "term->start() failed";
        return 1;
    }
    term->setFocus();

    // 第一步：等 shell 提示符起来，敲一条会打印出 marker 字符串的命令(基本
    // 管线是否还能正常工作的回归检查，跟之前的测试一样)。
    QTimer::singleShot(800, [term]() {
        QTest::keyClicks(term, QStringLiteral("echo ") + kMarker);
        QTest::keyClick(term, Qt::Key_Return);
    });

    // 第二步：cd 进临时目录，敲文件名的一部分前缀 + Tab，不回车——如果 Tab
    // 键真的到达了 bash 的 readline(而不是被 Qt 的焦点遍历吞掉)，bash 会
    // 把这个唯一匹配的文件名自动补全到当前输入行上，debugScreenText() 应该
    // 能看到完整文件名出现在还没执行的命令行里。
    QTimer::singleShot(1400, [term, tmpDir]() {
        QTest::keyClicks(term, QStringLiteral("cd ") + tmpDir);
        QTest::keyClick(term, Qt::Key_Return);
    });
    QTimer::singleShot(1800, [term]() {
        QTest::keyClicks(term, QStringLiteral("cat ") + kCompletionFileStem.left(10));
        QTest::keyClick(term, Qt::Key_Tab);
    });

    QElapsedTimer bulkTimer;
    // 第三步：检查前两步的结果，然后发起一条瞬间产生几千行输出的命令，开始
    // 计时，轮询等 kDoneMarker 出现在解析后的屏幕状态里。
    QTimer::singleShot(2400, [term, &bulkTimer]() {
        const QString screen = term->debugScreenText();
        g_basicOk = screen.contains(kMarker);
        g_tabOk = screen.contains(kCompletionFileStem); // 补全后文件名应该出现在当前输入行
        qWarning() << "basic echo marker found:" << g_basicOk;
        qWarning() << "tab completion expanded filename found:" << g_tabOk;
        if (!g_tabOk)
            qWarning().noquote() << "=== screen at tab-check point ===\n" << screen << "=== end ===";

        // 清掉可能已经补全出来但还没执行的那一行(Ctrl+C 起手，避免上一步
        // 万一真的补全成功但没回车，干扰下面的计时命令)。
        QTest::keyClick(term, Qt::Key_C, Qt::ControlModifier);
        QTest::keyClicks(term, QStringLiteral("seq 1 3000; echo ") + kDoneMarker);
        bulkTimer.start();
        QTest::keyClick(term, Qt::Key_Return);
    });

    // 轮询检查大段输出是否已经完整出现，每 50ms 查一次，最多等 6 秒。
    QTimer *pollTimer = new QTimer();
    pollTimer->setInterval(50);
    QObject::connect(pollTimer, &QTimer::timeout, [term, pollTimer, &bulkTimer]() {
        const QString screen = term->debugScreenText();
        if (screen.contains(kDoneMarker)) {
            g_bulkElapsedMs = bulkTimer.elapsed();
            pollTimer->stop();
            g_perfOk = g_bulkElapsedMs >= 0 && g_bulkElapsedMs < 800; // 之前实测 ~2000ms，定一个明显更严格的门槛
            qWarning() << "bulk output (seq 1 3000) end-to-end elapsed ms:" << g_bulkElapsedMs;

            const QPixmap pix = term->grab();
            const QString path = QStringLiteral("/tmp/qtvt_poc_screenshot.png");
            const bool saved = pix.save(path);
            qWarning() << "screenshot saved:" << saved << path;

            exitCode = (g_basicOk && g_tabOk && g_perfOk) ? 0 : 1;
            qWarning() << "RESULT basicOk=" << g_basicOk << "tabOk=" << g_tabOk << "perfOk=" << g_perfOk
                       << "exitCode=" << exitCode;
            qApp->quit();
        }
    });
    QTimer::singleShot(2500, [pollTimer]() { pollTimer->start(); });
    QTimer::singleShot(9000, [pollTimer]() {
        if (pollTimer->isActive()) {
            pollTimer->stop();
            qWarning() << "TIMEOUT waiting for bulk output done marker";
            qApp->quit();
        }
    });

    app.exec();
    return exitCode;
}
