// 主机指纹变化 e2e（P2 安全）：同一 host:port 先记录旧 host key，然后换一把
// 服务器 host key 再连，确认 SshWorker 报 Changed、能取到旧指纹和新指纹。
//
// 跑法：tools/host-key-tests/run_host_key_e2e.sh
// 参数：<port> <user> <clientKey> <knownHosts>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <QTimer>
#include <cstdio>

#include "ssh/sshworker.h"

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
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 5) {
        std::printf("用法: %s <port> <user> <clientKey> <knownHosts>\n", argv[0]);
        return 2;
    }
    SshWorker::ConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = static_cast<quint16>(QByteArray(argv[1]).toUShort());
    params.username = QString::fromLocal8Bit(argv[2]);
    params.privateKeyPath = QString::fromLocal8Bit(argv[3]);
    params.knownHostsPath = QString::fromLocal8Bit(argv[4]);

    SshWorker worker(params);
    bool prompted = false;
    bool finished = false;
    SshWorker::HostKeyStatus seenStatus = SshWorker::HostKeyStatus::Error;
    QString newFingerprint;
    QString oldFingerprint;
    QString error;

    QObject::connect(&worker, &SshWorker::hostKeyConfirmationNeeded, &app,
                     [&](SshWorker::HostKeyStatus status, const QString &newFp, const QString &oldFp,
                         const QString &host, quint16 port) {
                         prompted = true;
                         seenStatus = status;
                         newFingerprint = newFp;
                         oldFingerprint = oldFp;
                         check(host == QStringLiteral("127.0.0.1") && port == params.port,
                               QStringLiteral("信号带回 host/port"), QStringLiteral("%1:%2").arg(host).arg(port));
                         // 模拟用户点"拒绝"：不能自动接受变化后的指纹。
                         worker.answerHostKey(false, false);
                     });
    QObject::connect(&worker, &SshWorker::errorOccurred, &app, [&](const QString &message) {
        error = message;
    });
    QObject::connect(&worker, &SshWorker::disconnected, &app, [&]() { finished = true; });

    worker.start();
    QElapsedTimer timer;
    timer.start();
    while (!finished && timer.elapsed() < 20000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }

    check(prompted, QStringLiteral("触发了指纹确认"));
    check(seenStatus == SshWorker::HostKeyStatus::Changed, QStringLiteral("状态是 Changed"));
    check(!newFingerprint.isEmpty(), QStringLiteral("有新指纹"), newFingerprint);
    check(!oldFingerprint.isEmpty(), QStringLiteral("取到了旧指纹"), oldFingerprint);
    check(oldFingerprint != newFingerprint, QStringLiteral("旧/新指纹不同"));
    check(!error.isEmpty(), QStringLiteral("拒绝后连接失败并带原因"), error);

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
