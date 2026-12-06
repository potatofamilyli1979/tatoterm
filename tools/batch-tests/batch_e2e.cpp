// 多主机批量执行（P1-5）的端到端测试：真的 SshWorker 一次性 exec 模式，
// 连一个由脚本拉起来的私有 sshd。
//
// 覆盖：同一命令并发跑 3 个目标（全部成功 + 输出/退出码）、一个连不上的
// 目标失败、超时、取消。
//
// 跑法（必须用脚本，它负责起 sshd 和隔离 known_hosts）：
//   tools/build_against_app.sh tools/batch-tests/batch_e2e.cpp /tmp/batch_e2e
//   tools/batch-tests/run_batch_e2e.sh
//
// 参数：<port> <user> <clientKey>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QTcpServer>
#include <QThread>
#include <cstdio>
#include <functional>

#include "app/batchrunner.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    std::fflush(stdout);
    if (!ok)
        ++g_failures;
}

bool waitUntil(const std::function<bool()> &pred, int timeoutMs, const QString &what)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (pred())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    if (pred())
        return true;
    std::printf("  [超时] %s（%d ms）\n", qPrintable(what), timeoutMs);
    std::fflush(stdout);
    return false;
}

quint16 closedPort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0))
        return 0;
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

SshWorker::ConnectParams paramsFor(quint16 port, const QString &user, const QString &key,
                                   const QString &knownHosts)
{
    SshWorker::ConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = port;
    params.username = user;
    params.privateKeyPath = key;
    params.knownHostsPath = knownHosts;
    return params;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 4) {
        std::printf("用法: %s <port> <user> <clientKey>\n", argv[0]);
        return 2;
    }
    const quint16 port = static_cast<quint16>(QByteArray(argv[1]).toUShort());
    const QString user = QString::fromLocal8Bit(argv[2]);
    const QString key = QString::fromLocal8Bit(argv[3]);
    const QString knownHosts = QDir::homePath() + QStringLiteral("/.ssh/known_hosts");
    const SshWorker::ConnectParams base = paramsFor(port, user, key, knownHosts);

    {
        // 3 台成功。
        QVector<BatchTarget> targets;
        for (int i = 1; i <= 3; ++i) {
            BatchTarget target;
            target.name = QStringLiteral("host-%1").arg(i);
            target.params = base;
            targets.append(target);
        }
        BatchRunner runner;
        bool finished = false;
        QObject::connect(&runner, &BatchRunner::finished, &app, [&finished]() { finished = true; });
        runner.start(targets, QStringLiteral("echo BATCH-OK; exit 0"), 2, 30);
        check(waitUntil([&] { return finished; }, 30000, QStringLiteral("3 台跑完")),
              QStringLiteral("批量执行结束"));
        const QVector<BatchResult> results = runner.results();
        bool allOk = results.size() == 3;
        for (const BatchResult &result : results) {
            if (result.state != BatchResult::State::Success || result.exitCode != 0
                || !result.stdoutText.contains(QStringLiteral("BATCH-OK"))) {
                allOk = false;
            }
        }
        check(allOk, QStringLiteral("3 台都成功、退出码 0、输出正确"));
    }

    {
        // 一个连不上的目标失败，其余成功。
        QVector<BatchTarget> targets;
        for (int i = 1; i <= 3; ++i) {
            BatchTarget target;
            target.name = QStringLiteral("host-%1").arg(i);
            target.params = base;
            if (i == 2)
                target.params.port = closedPort();
            targets.append(target);
        }
        BatchRunner runner;
        bool finished = false;
        QObject::connect(&runner, &BatchRunner::finished, &app, [&finished]() { finished = true; });
        runner.start(targets, QStringLiteral("echo OK"), 3, 30);
        check(waitUntil([&] { return finished; }, 40000, QStringLiteral("含失败目标跑完")),
              QStringLiteral("失败批次结束"));
        const QVector<BatchResult> results = runner.results();
        check(results.size() == 3 && results.at(0).state == BatchResult::State::Success
                  && results.at(1).state == BatchResult::State::Failed
                  && results.at(2).state == BatchResult::State::Success,
              QStringLiteral("只有连不上的那台失败"));
        check(!results.at(1).error.isEmpty(), QStringLiteral("失败原因有内容"), results.at(1).error);
    }

    {
        // 超时。
        QVector<BatchTarget> targets;
        BatchTarget target;
        target.name = QStringLiteral("slow");
        target.params = base;
        targets.append(target);
        BatchRunner runner;
        bool finished = false;
        QObject::connect(&runner, &BatchRunner::finished, &app, [&finished]() { finished = true; });
        runner.start(targets, QStringLiteral("sleep 8"), 1, 2);
        check(waitUntil([&] { return finished; }, 10000, QStringLiteral("超时结束")),
              QStringLiteral("超时批次结束"));
        check(runner.results().size() == 1 && runner.results().first().state == BatchResult::State::Timeout,
              QStringLiteral("慢命令被标成超时"));
    }

    {
        // 取消。
        QVector<BatchTarget> targets;
        for (int i = 1; i <= 2; ++i) {
            BatchTarget target;
            target.name = QStringLiteral("host-%1").arg(i);
            target.params = base;
            targets.append(target);
        }
        BatchRunner runner;
        bool finished = false;
        QObject::connect(&runner, &BatchRunner::finished, &app, [&finished]() { finished = true; });
        runner.start(targets, QStringLiteral("sleep 20"), 2, 60);
        check(waitUntil([&] { return runner.results().at(0).state == BatchResult::State::Running; }, 10000,
                        QStringLiteral("进入运行态")),
              QStringLiteral("任务跑起来了"));
        runner.cancel();
        check(finished, QStringLiteral("取消后立即结束"));
        bool allCancelled = true;
        for (const BatchResult &result : runner.results()) {
            if (result.state != BatchResult::State::Cancelled)
                allCancelled = false;
        }
        check(allCancelled, QStringLiteral("结果都标成已取消"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
