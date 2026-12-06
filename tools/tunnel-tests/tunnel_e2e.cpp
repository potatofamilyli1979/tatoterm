// 端口转发规则持久化（P1-1）的端到端测试：真的 SshSession + 真的私有 sshd。
//
// 验的是"连接配置里保存的规则 → 连上自动启动"这条链：
//   QVector<TunnelRule> → SshConnectParams.tunnelRules → SshSession 连上后
//   SshTunnelManager 自动 addRule() → 本地监听真的能过 SSH 通道访问目标。
//
// 三类规则都走一遍：本地转发、远端转发（端口让服务端挑之外的固定端口）、
// 动态 SOCKS5（自己说一遍握手）。纯 JSON/合法性在
// tools/unit-tests/tunnel_rules.cpp。
//
// 跑法（必须用脚本，它负责起 sshd 和隔离 HOME/known_hosts）：
//   tools/build_against_app.sh tools/tunnel-tests/tunnel_e2e.cpp /tmp/tunnel_e2e
//   tools/tunnel-tests/run_tunnel_e2e.sh
//
// 参数：<port> <user> <clientKey>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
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
    std::fflush(stdout);
    return false;
}

// 本机的回声服务：转发通道最后要访问的就是它。
class EchoServer : public QTcpServer
{
public:
    using QTcpServer::QTcpServer;

protected:
    void incomingConnection(qintptr socketDescriptor) override
    {
        auto *socket = new QTcpSocket(this);
        socket->setSocketDescriptor(socketDescriptor);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
            const QByteArray data = socket->readAll();
            socket->write(data); // 原样回显
            socket->flush();
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
};

// 让内核挑一个空闲端口再立刻释放。测试里两端都在本机，撞上的概率极低；
// 真撞上会以"连接不上"失败，重跑一次即可。
quint16 freePort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0))
        return 0;
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

// 经某个本地端口发一段数据，等它原样回来。**不能用 waitForReadyRead 死等**：
// 转发的 GUI 侧要靠主线程事件循环搬数据，阻塞在这里会把转发本身饿死。
bool echoThroughPort(quint16 port, const QByteArray &message, int timeoutMs = 8000)
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!waitUntil([&] { return socket.state() == QAbstractSocket::ConnectedState
                                || socket.state() == QAbstractSocket::UnconnectedState; },
                   3000, QStringLiteral("连上转发端口"))) {
        return false;
    }
    if (socket.state() != QAbstractSocket::ConnectedState)
        return false;

    socket.write(message);
    socket.flush();
    if (!waitUntil([&] { return socket.bytesAvailable() >= message.size(); }, timeoutMs,
                   QStringLiteral("收到回显"))) {
        return false;
    }
    return socket.readAll() == message;
}

// 最小 SOCKS5 客户端：只支持无认证 + IPv4 CONNECT，够验通动态转发。
bool socks5Echo(quint16 socksPort, quint16 targetPort, const QByteArray &message, int timeoutMs = 8000)
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, socksPort);
    if (!waitUntil([&] { return socket.state() == QAbstractSocket::ConnectedState
                                || socket.state() == QAbstractSocket::UnconnectedState; },
                   3000, QStringLiteral("连上 SOCKS5 端口"))) {
        return false;
    }
    if (socket.state() != QAbstractSocket::ConnectedState)
        return false;

    socket.write(QByteArray::fromHex("050100"));
    socket.flush();
    if (!waitUntil([&] { return socket.bytesAvailable() >= 2; }, 3000, QStringLiteral("SOCKS5 握手应答")))
        return false;
    if (socket.read(2) != QByteArray::fromHex("0500"))
        return false;

    QByteArray request = QByteArray::fromHex("05010001");
    request.append(QByteArray::fromHex("7f000001")); // 127.0.0.1
    request.append(char((targetPort >> 8) & 0xff));
    request.append(char(targetPort & 0xff));
    socket.write(request);
    socket.flush();
    if (!waitUntil([&] { return socket.bytesAvailable() >= 10; }, 3000, QStringLiteral("SOCKS5 CONNECT 应答")))
        return false;
    const QByteArray reply = socket.read(10);
    if (reply.size() != 10 || reply.at(0) != char(0x05) || reply.at(1) != char(0x00))
        return false;

    socket.write(message);
    socket.flush();
    if (!waitUntil([&] { return socket.bytesAvailable() >= message.size(); }, timeoutMs,
                   QStringLiteral("SOCKS5 回显"))) {
        return false;
    }
    return socket.readAll() == message;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));

    if (argc < 4) {
        std::printf("用法: %s <port> <user> <clientKey>\n", argv[0]);
        return 2;
    }
    const quint16 port = static_cast<quint16>(QByteArray(argv[1]).toUShort());
    const QString user = QString::fromLocal8Bit(argv[2]);
    const QString key = QString::fromLocal8Bit(argv[3]);

    EchoServer echo;
    if (!echo.listen(QHostAddress::LocalHost, 0)) {
        std::printf("回声服务起不来：%s\n", qPrintable(echo.errorString()));
        return 2;
    }
    const quint16 targetPort = echo.serverPort();
    const quint16 localPort = freePort();
    const quint16 remotePort = freePort();
    const quint16 socksPort = freePort();
    if (localPort == 0 || remotePort == 0 || socksPort == 0) {
        std::printf("挑不到空闲端口\n");
        return 2;
    }

    TunnelRule localRule;
    localRule.type = TunnelType::Local;
    localRule.listenPort = localPort;
    localRule.targetHost = QStringLiteral("127.0.0.1");
    localRule.targetPort = targetPort;

    TunnelRule remoteRule;
    remoteRule.type = TunnelType::Remote;
    remoteRule.bindAddress = QStringLiteral("127.0.0.1");
    remoteRule.listenPort = remotePort;
    remoteRule.targetHost = QStringLiteral("127.0.0.1");
    remoteRule.targetPort = targetPort;

    TunnelRule socksRule;
    socksRule.type = TunnelType::Dynamic;
    socksRule.listenPort = socksPort;

    SshConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = port;
    params.username = user;
    params.privateKeyPath = key;
    // 脚本把测试主机的指纹写进了隔离 HOME 里的 known_hosts；显式指过去，
    // 别让 libssh 去读用户自己的 ~/.ssh/known_hosts（测试 host key 每次都变）。
    params.knownHostsPath = QDir::homePath() + QStringLiteral("/.ssh/known_hosts");
    params.displayName = QStringLiteral("tunnel-e2e");
    // 关键：规则从"连接配置"里带进来，而不是测试自己去调 addRule()。
    params.tunnelRules = {localRule, remoteRule, socksRule};

    SshSession session(params, nullptr);
    bool connected = false;
    QObject::connect(&session, &SessionView::stateChanged, &app,
                     [&connected](ConnectionState state) {
                         if (state == ConnectionState::Connected)
                             connected = true;
                     });

    if (!waitUntil([&] { return connected; }, 20000, QStringLiteral("SSH 连上"))) {
        std::printf("连接测试 sshd 超时/失败\n");
        return 1;
    }
    check(true, QStringLiteral("SSH 连上测试 sshd"));

    // 会话内监控的采样脚本也一起验一下：新脚本多了 df 全挂载点和 Top 进程，
    // 解析端如果认不出来，状态栏那行会是空的。
    check(waitUntil([&] { return !session.monitorText().isEmpty(); }, 10000,
                    QStringLiteral("收到监控采样")),
          QStringLiteral("监控摘要出现"));
    check(session.monitorText().contains(QStringLiteral("CPU"))
              || session.monitorText().contains(QStringLiteral("内存")),
          QStringLiteral("监控摘要里有 CPU/内存"), session.monitorText());

    // 三条规则都是"连上自动启动"的；本地监听应该已经在了。远端转发要等服务端
    // 确认，SOCKS5 与本地一样是本地监听。
    check(echoThroughPort(localPort, QByteArrayLiteral("ping-local")),
          QStringLiteral("本地转发：经保存的规则自动启动并回显"));
    check(socks5Echo(socksPort, targetPort, QByteArrayLiteral("ping-socks5")),
          QStringLiteral("动态 SOCKS5：握手 + 转发 + 回显"));
    // 三条规则（本地/远程/动态）都启动后 activeCount 应该是 3；远程那条要等
    // 服务端确认监听。这一步先单独把"规则有没有起来"和"数据通不通"分开。
    waitUntil([&] { return session.tunnelCount() >= 3; }, 5000, QStringLiteral("三条规则都启动"));
    check(session.tunnelCount() >= 3, QStringLiteral("保存的三条规则都进入运行态"),
          QString::number(session.tunnelCount()));

    // 远端监听是异步确认的，给 sshd 一点时间；连不上就重试到超时。
    bool remoteOk = false;
    QElapsedTimer remoteTimer;
    remoteTimer.start();
    while (remoteTimer.elapsed() < 8000 && !remoteOk) {
        remoteOk = echoThroughPort(remotePort, QByteArrayLiteral("ping-remote"), 500);
        if (!remoteOk) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QThread::msleep(100);
        }
    }
    check(remoteOk, QStringLiteral("远程转发：经保存的规则自动启动并回显"));

    session.disconnectSession();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 100);

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
