// AI 工具执行链路（P1-8）：SshSession::runAssistantTool() 真的在私有 sshd 上
// 开一条新的 exec 连接跑只读命令，并回传退出码/输出。
//
// 跑法：tools/ai-tool-tests/run_ai_tool_e2e.sh
// 参数：<port> <user> <clientKey>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <cstdio>
#include <functional>

#include "terminal/sshsession.h"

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
    return false;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc < 4) {
        std::printf("用法: %s <port> <user> <clientKey>\n", argv[0]);
        return 2;
    }
    const quint16 port = static_cast<quint16>(QByteArray(argv[1]).toUShort());
    const QString user = QString::fromLocal8Bit(argv[2]);
    const QString key = QString::fromLocal8Bit(argv[3]);

    SshConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = port;
    params.username = user;
    params.privateKeyPath = key;
    params.knownHostsPath = QDir::homePath() + QStringLiteral("/.ssh/known_hosts");
    params.displayName = QStringLiteral("ai-tool-e2e");

    SshSession session(params, nullptr);
    session.show();
    check(waitUntil([&] { return session.state() == ConnectionState::Connected; }, 20000,
                    QStringLiteral("SSH 连上")),
          QStringLiteral("SSH 会话连上测试 sshd"));

    bool toolDone = false;
    bool toolOk = false;
    int toolExit = -1;
    QString toolOutput;
    bool started = session.runAssistantTool(
        QStringLiteral("printf 'TOOL-E2E\\n'; id -un"),
        [&](bool ok, int exitCode, const QString &output) {
            toolDone = true;
            toolOk = ok;
            toolExit = exitCode;
            toolOutput = output;
        });
    check(started, QStringLiteral("工具调用已启动"));
    check(waitUntil([&] { return toolDone; }, 30000, QStringLiteral("工具结束")),
          QStringLiteral("工具执行结束"));
    check(toolOk && toolExit == 0, QStringLiteral("工具退出码 0"), QString::number(toolExit));
    check(toolOutput.contains(QStringLiteral("TOOL-E2E")) && toolOutput.contains(user),
          QStringLiteral("工具输出正确"), toolOutput);

    // 命令本身失败（退出码非 0）仍然是"执行完成"，输出要带回来。
    toolDone = false;
    toolOk = false;
    toolExit = -1;
    started = session.runAssistantTool(QStringLiteral("command_that_does_not_exist_12345"),
                                       [&](bool ok, int exitCode, const QString &output) {
                                           toolDone = true;
                                           toolOk = ok;
                                           toolExit = exitCode;
                                           toolOutput = output;
                                       });
    check(started, QStringLiteral("第二个工具调用已启动"));
    check(waitUntil([&] { return toolDone; }, 30000, QStringLiteral("第二个工具结束")),
          QStringLiteral("第二个工具结束"));
    check(toolOk && toolExit != 0 && !toolOutput.isEmpty(),
          QStringLiteral("命令失败但输出/退出码回传"), QStringLiteral("%1 %2").arg(toolExit).arg(toolOutput));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
