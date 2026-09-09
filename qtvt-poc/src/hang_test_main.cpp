// 复现并验证 ptyqt 阻塞读循环把 GUI 主线程堵死的那个 bug,见
// src/terminal/experimental/ptyqt/VENDORED.md 的"本地修改"一节。
//
// 触发条件是"某一次 read 恰好把可读数据取到 1024 的整边界上,并且之后不再有新
// 数据到达"。后半句是关键:如果紧接着还有数据(比如 shell 马上要画的提示符),
// 那次阻塞的 read 会被新数据唤醒,只表现成一次几乎看不见的卡顿;用户是在
// history 跑完、shell 安静下来之后卡死的,正好落在"之后没有新数据"这一种。
//
// 所以这里不靠随机输出撞概率(试过,四十轮一次都没撞上),直接构造:
//   sleep 0.3  —— 把"回显命令本身"那一波数据和"命令输出"那一波隔开,否则两波
//                 粘在一起,总字节数就不是 1024 的整数倍了
//   printf 1024 个 'A'(不含换行,避免 ONLCR 把 \n 展开成 \r\n 改变字节数)
//   sleep 999  —— 保证之后确实再无任何数据
// 于是那 1024 字节独立成为一波:read 返回 1024 → 上游循环判定"还没读完" →
// 再 read → 永久阻塞。
//
// 判据是"事件循环还转不转",不是"程序有没有崩"。看门狗必须跑在独立的普通线程
// 上而不是 QTimer 上:第一版就是用 QTimer 写的,结果 bug 复现时整个事件循环被
// read() 堵死,定时器根本不触发,检测代码自己也一起哑了,测试只能被外部 timeout
// 强杀、连一行说明都打不出来。
#include <QApplication>
#include <QElapsedTimer>
#include <QTest>
#include <QTimer>
#include <QDebug>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "terminal/experimental/termwidget.h"

namespace {
std::atomic<qint64> g_heartbeat{0};
std::atomic<bool> g_finished{false};
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermHangTest"));

    auto *term = new TermWidget();
    term->resize(900, 500);
    term->show();
    term->start(QStringLiteral("/bin/bash"));
    term->setFocus();

    static QElapsedTimer clock;
    clock.start();

    // GUI 线程每 50ms 更新一次心跳。
    auto *beat = new QTimer(&app);
    beat->setInterval(50);
    QObject::connect(beat, &QTimer::timeout, []() { g_heartbeat.store(clock.elapsed()); });
    beat->start();

    // 看门狗线程:心跳超过 5 秒没更新就判定卡死。用 _Exit 而不是 qApp->quit()
    // ——事件循环已经死了,quit 递不进去。
    std::thread([]() {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            if (g_finished.load())
                return;
            const qint64 stale = clock.elapsed() - g_heartbeat.load();
            if (stale > 5000) {
                std::fprintf(stderr, "HUNG: GUI 事件循环停止响应 %lld ms(主线程卡在 pty 读取里)\n",
                             static_cast<long long>(stale));
                std::fprintf(stderr, "RESULT hung= true\n");
                std::fflush(stderr);
                std::_Exit(1);
            }
        }
    }).detach();

    QTimer::singleShot(1200, [term]() {
        QTest::keyClicks(term, QStringLiteral("sleep 0.3; printf 'A%.0s' $(seq 1024); sleep 999"));
        QTest::keyClick(term, Qt::Key_Return);
    });

    // 没卡死的话那条 sleep 999 会一直挂着,得主动收尾:给足 15 秒(远超看门狗
    // 判定卡死所需的 5 秒),到点还活着就说明事件循环全程正常。
    QTimer::singleShot(15000, &app, &QApplication::quit);

    app.exec();
    g_finished.store(true);

    qWarning() << "RESULT hung= false (跑完全程，事件循环始终有响应)";
    return 0;
}
