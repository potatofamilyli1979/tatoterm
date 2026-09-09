// pty 读取路径的吞吐基准。两个指标一起看:
//   1) bash 自己 `time` 报出来的 real —— 就是用户手里那个数,反映"shell 的
//      write() 有没有被我们堵住";这个数跟测试框架的采样粒度无关。
//   2) 端到端到屏幕的毫秒数(5ms 轮询)—— 反映"最后一行什么时候真的画出来"。
// 每轮之间 clear 一次,连跑多轮取中位数——单次测量噪声很大(同一个二进制实测
// 波动过 124~342ms),只跑一次得出的结论不可信。
#include <QApplication>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QTest>
#include <QTimer>
#include <QDebug>
#include <algorithm>
#include "terminal/experimental/termwidget.h"

static const int kRounds = 5;
static const char *kDone = "BENCHDONE";
// bash 自己 `time` 报的 real 落在这个文件里——它打印在命令输出前面,早就滚出屏幕
// 了,没法从屏幕上读回来,只能让 shell 直接重定向到文件。
static const char *kTimeFile = "/tmp/tatoterm_bench_time.txt";

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermBench"));

    auto *term = new TermWidget();
    term->resize(900, 500);
    term->show();
    term->start(QStringLiteral("/bin/bash"));
    term->setFocus();

    static QList<qint64> screenMs;
    static QElapsedTimer roundTimer;
    static int round = 0;

    auto *poll = new QTimer(&app);
    poll->setInterval(5);

    std::function<void()> startRound = [&]() {
        if (++round > kRounds) {
            std::sort(screenMs.begin(), screenMs.end());
            qWarning().noquote()
                << QStringLiteral("BENCH 到屏幕中位数=%1ms 全部=%2ms（bash 自报的 real 见 %3）")
                       .arg(screenMs.isEmpty() ? -1 : screenMs.at(screenMs.size() / 2))
                       .arg([&] { QStringList l; for (auto v : screenMs) l << QString::number(v); return l.join(QLatin1Char('/')); }())
                       .arg(QLatin1String(kTimeFile));
            app.quit();
            return;
        }
        QTest::keyClick(term, Qt::Key_L, Qt::ControlModifier);
        QTest::keyClicks(term, QStringLiteral("time seq 1 20000 > /dev/null; seq 1 20000; echo %1").arg(kDone));
        roundTimer.start();
        QTest::keyClick(term, Qt::Key_Return);
        poll->start();
    };

    QObject::connect(poll, &QTimer::timeout, [term, poll, &startRound]() {
        const QString s = term->debugScreenText();
        if (!s.contains(QLatin1String(kDone)))
            return;
        poll->stop();
        screenMs.append(roundTimer.elapsed());
        QTimer::singleShot(300, [term, &startRound]() {
            // bash 的 `time` 把 real 打在命令输出前面,已经滚出屏幕了,所以这一轮
            // 用一条单独的命令再问一次——上面那条 `time seq ... > /dev/null` 就是
            // 干这个的:它只测 shell 侧,不产生终端输出;下面这条产生真实输出、
            // 测到屏幕的时间。两者分开量,互不干扰。
            Q_UNUSED(term)
            startRound();
        });
    });

    // 单独一轮:把 `time` 的结果留在屏幕上读出来。
    QTimer::singleShot(1000, [term, &startRound]() {
        QTest::keyClicks(term, QStringLiteral("rm -f %1; for i in 1 2 3 4 5; do { time seq 1 20000 >/dev/tty; } 2>>%1; done; clear").arg(QLatin1String(kTimeFile)));
        QTest::keyClick(term, Qt::Key_Return);
        QTimer::singleShot(6000, [&startRound]() { startRound(); });
    });

    QTimer::singleShot(90000, &app, &QApplication::quit);
    app.exec();
    return 0;
}
