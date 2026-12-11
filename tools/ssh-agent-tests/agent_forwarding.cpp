// 端到端：本机 ssh-agent → SshWorker 的 agent 转发 → 私有 sshd 上的
// `ssh-add -l`。不涉及 GUI；用临时 HOME/known_hosts，不碰用户 ~/.ssh。
#include <QCoreApplication>
#include <QTimer>
#include <QDebug>
#include <cstdio>

#include "ssh/sshworker.h"

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 5) {
        std::fprintf(stderr, "用法: %s <port> <user> <client-key> <known-hosts>\n", argv[0]);
        return 2;
    }
    SshWorker::ConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = static_cast<quint16>(QString::fromLocal8Bit(argv[1]).toUInt());
    params.username = QString::fromLocal8Bit(argv[2]);
    params.privateKeyPath = QString::fromLocal8Bit(argv[3]);
    params.knownHostsPath = QString::fromLocal8Bit(argv[4]);
    params.forwardAgent = true;
    params.cols = 100;
    params.rows = 30;

    SshWorker worker(params);
    QByteArray output;
    bool done = false;
    bool failed = false;

    QObject::connect(&worker, &SshWorker::hostKeyConfirmationNeeded, &worker,
                     [&worker](SshWorker::HostKeyStatus, const QString &, const QString &, const QString &, quint16) {
                         worker.answerHostKey(true, true);
                     });
    QObject::connect(&worker, &SshWorker::connected, &worker, [&worker]() {
        worker.sendData("ssh-add -l; echo TT_DONE\n");
    });
    QObject::connect(&worker, &SshWorker::dataReceived, &app, [&](const QByteArray &data) {
        output += data;
        // 命令本身会被 pty 回显，不能拿 TT_DONE 当完成标记（回显里也有）。
        // 等 ssh-add 的真实结果：指纹或“没有身份”，或者超时。
        if (!done && (output.contains("SHA256:") || output.contains("no identities")
                      || output.contains("Agent not available"))) {
            done = true;
            app.quit();
        }
    });
    QObject::connect(&worker, &SshWorker::errorOccurred, &app, [&](const QString &message) {
        std::fprintf(stderr, "worker error: %s\n", qPrintable(message));
        failed = true;
        app.quit();
    });
    QObject::connect(&worker, &SshWorker::disconnected, &app, [&]() {
        if (!done)
            app.quit();
    });
    QTimer::singleShot(20000, &app, [&]() {
        std::fprintf(stderr, "timeout waiting for agent forwarding\n");
        failed = true;
        app.quit();
    });

    worker.start();
    app.exec();
    worker.requestStop();
    worker.wait();
    output.replace("\r", "");
    std::printf("---- remote output ----\n%s\n-----------------------\n", output.constData());
    if (failed || !done)
        return 1;
    const QString outputText = QString::fromUtf8(output);
    if (outputText.contains(QStringLiteral("no identities"), Qt::CaseInsensitive)
        || outputText.contains(QStringLiteral("Agent not available"), Qt::CaseInsensitive)) {
        std::fprintf(stderr, "agent forwarding failed: remote agent has no identities\n");
        return 1;
    }
    if (!outputText.contains(QStringLiteral("SHA256:"))) {
        std::fprintf(stderr, "agent forwarding failed: no SHA256 fingerprint in output\n");
        return 1;
    }
    std::printf("agent forwarding OK\n");
    return 0;
}
