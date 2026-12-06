// 部署引擎（P1-6）的 SSH 端到端测试：DeployRunner → BatchRunner →
// SshWorker exec，在私有 sshd 上真的 plan/apply/rollback 一个文件 + 命令
// 步骤。
//
// 跑法：tools/deploy-tests/run_deploy_e2e.sh（负责起 sshd、隔离 known_hosts）
// 参数：<port> <user> <clientKey>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QThread>
#include <cstdio>
#include <functional>

#include "app/deployrunner.h"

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

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("<打不开>");
    return QString::fromUtf8(file.readAll());
}

void writeFile(const QString &path, const QString &text)
{
    QFile file(path);
    file.open(QIODevice::WriteOnly | QIODevice::Truncate);
    file.write(text.toUtf8());
    file.close();
}

QString statusOf(const DeployHostResult &host, const QString &id)
{
    for (const DeployStepOutcome &outcome : host.outcomes) {
        if (outcome.id == id)
            return outcome.status;
    }
    return {};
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

    const QString dirPath = QStringLiteral("/tmp/tatoterm-deploy-e2e-%1").arg(QCoreApplication::applicationPid());
    QDir().mkpath(dirPath);
    const QString target = dirPath + QStringLiteral("/app.conf");
    const QString marker = dirPath + QStringLiteral("/marker");
    QFile::remove(target);
    QFile::remove(marker);

    SshWorker::ConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = port;
    params.username = user;
    params.privateKeyPath = key;
    params.knownHostsPath = knownHosts;
    BatchTarget host;
    host.name = QStringLiteral("deploy-target");
    host.params = params;
    const QVector<BatchTarget> targets{host};

    DeployPlan plan;
    plan.name = QStringLiteral("e2e");
    DeployStep file;
    file.type = DeployStep::Type::File;
    file.id = QStringLiteral("conf");
    file.path = target;
    file.content = QStringLiteral("deployed by e2e\n");
    file.mode = QStringLiteral("0644");
    DeployStep cmd;
    cmd.type = DeployStep::Type::Command;
    cmd.id = QStringLiteral("marker");
    cmd.command = QStringLiteral("printf done > \"%1\"").arg(marker);
    cmd.check = QStringLiteral("test -f \"%1\"").arg(marker);
    cmd.undo = QStringLiteral("rm -f \"%1\"").arg(marker);
    plan.steps = {file, cmd};

    DeployRunner runner;
    runner.setPlan(plan);
    bool finished = false;
    QObject::connect(&runner, &DeployRunner::finished, &app, [&finished]() { finished = true; });

    // 1. plan：文件不存在 → CHANGE。
    runner.startPlan(targets, 1, 30);
    check(waitUntil([&] { return finished; }, 30000, QStringLiteral("plan 结束")), QStringLiteral("plan 完成"));
    check(runner.results().size() == 1 && runner.results().first().ok,
          QStringLiteral("plan 结果正常"), runner.results().value(0).error);
    check(statusOf(runner.results().value(0), QStringLiteral("conf")) == QStringLiteral("CHANGE"),
          QStringLiteral("plan 看到文件缺失"));

    // 2. apply：写文件 + marker。
    finished = false;
    runner.startApply(targets, 1, 30);
    check(waitUntil([&] { return finished; }, 30000, QStringLiteral("apply 结束")), QStringLiteral("apply 完成"));
    check(runner.results().value(0).ok, QStringLiteral("apply 成功"), runner.results().value(0).error);
    check(statusOf(runner.results().value(0), QStringLiteral("conf")) == QStringLiteral("CHANGED")
              && statusOf(runner.results().value(0), QStringLiteral("marker")) == QStringLiteral("CHANGED"),
          QStringLiteral("apply 两个步骤 CHANGED"));
    check(readFile(target) == QStringLiteral("deployed by e2e\n"), QStringLiteral("远端文件写入"),
          readFile(target));
    check(QFile::exists(marker), QStringLiteral("远端命令执行"));

    // 3. 再 apply：幂等 SKIPPED。
    finished = false;
    runner.startApply(targets, 1, 30);
    check(waitUntil([&] { return finished; }, 30000, QStringLiteral("apply2 结束")),
          QStringLiteral("第二次 apply 完成"));
    check(statusOf(runner.results().value(0), QStringLiteral("conf")) == QStringLiteral("SKIPPED")
              && statusOf(runner.results().value(0), QStringLiteral("marker")) == QStringLiteral("SKIPPED"),
          QStringLiteral("第二次 apply 全部 SKIPPED"));
    check(runner.canRollback(), QStringLiteral("可以回滚"));

    // 4. rollback：删除新建文件 + undo marker。
    finished = false;
    runner.startRollback(1, 30);
    check(waitUntil([&] { return finished; }, 30000, QStringLiteral("rollback 结束")),
          QStringLiteral("rollback 完成"));
    check(runner.results().value(0).ok, QStringLiteral("rollback 成功"), runner.results().value(0).error);
    check(!QFile::exists(target) && !QFile::exists(marker), QStringLiteral("回滚删除新建文件和 marker"));

    // 5. 已存在文件的备份/恢复。
    writeFile(target, QStringLiteral("original\n"));
    finished = false;
    runner.startApply(targets, 1, 30);
    check(waitUntil([&] { return finished; }, 30000, QStringLiteral("restore apply 结束")),
          QStringLiteral("覆盖前 apply 完成"));
    check(readFile(target) == QStringLiteral("deployed by e2e\n"), QStringLiteral("覆盖原文件"),
          readFile(target));
    finished = false;
    runner.startRollback(1, 30);
    check(waitUntil([&] { return finished; }, 30000, QStringLiteral("restore rollback 结束")),
          QStringLiteral("覆盖后 rollback 完成"));
    check(readFile(target) == QStringLiteral("original\n"), QStringLiteral("回滚恢复原内容"),
          readFile(target));

    QFile::remove(target);
    QFile::remove(marker);
    QDir(dirPath).removeRecursively();

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
