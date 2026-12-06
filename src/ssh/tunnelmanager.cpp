#include "ssh/tunnelmanager.h"

#include <QAbstractSocket>
#include <QDebug>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

#include "ssh/sshworker.h"

namespace
{
// SOCKS5 应答。code=0 表示成功；失败时用 05（连接被拒绝的通用替代）之类。
QByteArray socksReply(quint8 code)
{
    QByteArray reply;
    reply.append(char(0x05));
    reply.append(char(code));
    reply.append(char(0x00));
    reply.append(char(0x01)); // IPv4
    reply.append(4, '\0');
    reply.append(2, '\0');
    return reply;
}

QString endpoint(const QString &host, quint16 port)
{
    return QStringLiteral("%1:%2").arg(host).arg(port);
}
} // namespace

struct SshTunnelManager::Conn
{
    QTcpSocket *socket = nullptr;
    int ruleId = 0;
    int tunnelId = 0;
    bool ready = false;       // 通道已打开（本地/动态）；远程是"本机目标已连上"
    bool socksReplied = false; // 动态：CONNECT 的成功/失败应答只发一次
    int socksStage = 0;        // 0=等 greeting，1=等 CONNECT 请求，2=已解析
    QByteArray socksBuffer;
    QByteArray pendingToRemote;
    QByteArray pendingToSocket;
    quint64 up = 0;
    quint64 down = 0;
};

struct SshTunnelManager::Rule
{
    int id = 0;
    Type type = Type::Local;
    quint16 listenPort = 0;     // 本地/动态：本地监听端口；远程：请求的远端端口
    QString targetHost;         // 本地/远程：目标主机
    quint16 targetPort = 0;
    QString bindAddress;        // 远程：远端监听地址（空 = 服务端决定）
    QTcpServer *server = nullptr;
    int forwardId = 0;          // 远程
    quint16 boundPort = 0;      // 远程：服务端实际分配的端口
    QString state;
    QHash<int, Conn *> byTunnel;
    QHash<QTcpSocket *, Conn *> bySocket;
};

SshTunnelManager::SshTunnelManager(SshWorker *worker, QObject *parent) : QObject(parent), m_worker(worker)
{
    // 这些信号都是从 worker 线程发出来的，带上下文对象 this 才是队列投递，
    // 回调才会跑在 GUI 线程上。
    connect(worker, &SshWorker::tunnelOpened, this, &SshTunnelManager::handleTunnelOpened);
    connect(worker, &SshWorker::tunnelOpenFailed, this,
            [this](int tunnelId, const QString &message) { handleTunnelFailed(tunnelId, message); });
    connect(worker, &SshWorker::tunnelData, this, &SshTunnelManager::handleTunnelData);
    connect(worker, &SshWorker::tunnelClosed, this, &SshTunnelManager::handleTunnelClosed);
    connect(worker, &SshWorker::remoteForwardReady, this, [this](int forwardId, quint16 boundPort) {
        if (Rule *r = ruleForForward(forwardId)) {
            r->boundPort = boundPort;
            r->state = tr("监听中");
            emit changed();
        }
    });
    connect(worker, &SshWorker::remoteForwardFailed, this, [this](int forwardId, const QString &message) {
        qWarning() << "[tunnel] remoteForwardFailed" << forwardId << message;
        if (Rule *r = ruleForForward(forwardId)) {
            r->state = tr("失败：%1").arg(message);
            emit changed();
        }
    });
    connect(worker, &SshWorker::remoteForwardIncoming, this, &SshTunnelManager::handleRemoteIncoming);
}

SshTunnelManager::~SshTunnelManager()
{
    m_shuttingDown = true;
    const QList<int> ids = m_rules.keys();
    for (int id : ids)
        remove(id);
}

SshTunnelManager::Rule *SshTunnelManager::rule(int ruleId) const
{
    return m_rules.value(ruleId, nullptr);
}

SshTunnelManager::Rule *SshTunnelManager::ruleForForward(int forwardId) const
{
    for (Rule *r : m_rules) {
        if (r->forwardId == forwardId)
            return r;
    }
    return nullptr;
}

bool SshTunnelManager::startServer(Rule *r, QString *error)
{
    auto *server = new QTcpServer(this);
    if (!server->listen(QHostAddress::LocalHost, r->listenPort)) {
        if (error != nullptr)
            *error = server->errorString();
        delete server;
        return false;
    }
    r->server = server;
    const int ruleId = r->id;
    connect(server, &QTcpServer::newConnection, this, [this, ruleId]() { onNewConnection(ruleId); });
    return true;
}

int SshTunnelManager::addLocal(quint16 listenPort, const QString &targetHost, quint16 targetPort, QString *error)
{
    if (listenPort == 0 || targetPort == 0 || targetHost.trimmed().isEmpty()) {
        if (error != nullptr)
            *error = tr("本地端口、目标主机、目标端口都要填");
        return 0;
    }

    auto *r = new Rule;
    r->id = m_nextRuleId++;
    r->type = Type::Local;
    r->listenPort = listenPort;
    r->targetHost = targetHost.trimmed();
    r->targetPort = targetPort;
    if (!startServer(r, error)) {
        delete r;
        return 0;
    }
    r->state = tr("监听中");
    m_rules.insert(r->id, r);
    emit changed();
    return r->id;
}

int SshTunnelManager::addDynamic(quint16 listenPort, QString *error)
{
    if (listenPort == 0) {
        if (error != nullptr)
            *error = tr("本地端口不能为空");
        return 0;
    }
    auto *r = new Rule;
    r->id = m_nextRuleId++;
    r->type = Type::Dynamic;
    r->listenPort = listenPort;
    if (!startServer(r, error)) {
        delete r;
        return 0;
    }
    r->state = tr("监听中");
    m_rules.insert(r->id, r);
    emit changed();
    return r->id;
}

int SshTunnelManager::addRemote(const QString &bindAddress, quint16 bindPort, const QString &localHost,
                                quint16 localPort, QString *error)
{
    // 远端端口允许 0：sshd 会自己挑一个，实际端口在 remoteForwardReady()
    // 里回来。配置里的"让服务端决定"就是靠这个语义。
    if (localPort == 0 || localHost.trimmed().isEmpty()) {
        if (error != nullptr)
            *error = tr("本机目标主机、本机目标端口都要填");
        return 0;
    }
    if (!m_worker) {
        if (error != nullptr)
            *error = tr("连接已经断开");
        return 0;
    }

    auto *r = new Rule;
    r->id = m_nextRuleId++;
    r->type = Type::Remote;
    r->bindAddress = bindAddress.trimmed();
    r->listenPort = bindPort;
    r->targetHost = localHost.trimmed();
    r->targetPort = localPort;
    r->state = tr("等待服务端确认…");
    r->forwardId = m_worker->requestRemoteForward(r->bindAddress, bindPort);
    m_rules.insert(r->id, r);
    emit changed();
    return r->id;
}

int SshTunnelManager::addRule(const TunnelRule &rule, QString *error)
{
    if (!rule.isValid()) {
        if (error != nullptr)
            *error = tr("规则不完整");
        return 0;
    }
    switch (rule.type) {
    case TunnelType::Local:
        return addLocal(rule.listenPort, rule.targetHost, rule.targetPort, error);
    case TunnelType::Dynamic:
        return addDynamic(rule.listenPort, error);
    case TunnelType::Remote:
        return addRemote(rule.bindAddress, rule.listenPort, rule.targetHost, rule.targetPort, error);
    }
    return 0;
}

void SshTunnelManager::remove(int ruleId)
{
    Rule *r = m_rules.take(ruleId);
    if (r == nullptr)
        return;

    const QList<Conn *> conns = r->byTunnel.values();
    for (Conn *conn : conns)
        dropConn(r, conn, true);

    if (r->server != nullptr) {
        r->server->close();
        r->server->deleteLater();
    }
    if (r->forwardId != 0 && m_worker)
        m_worker->cancelRemoteForward(r->forwardId);

    delete r;
    if (!m_shuttingDown)
        emit changed();
}

QVector<SshTunnelManager::RuleView> SshTunnelManager::rules() const
{
    QVector<RuleView> out;
    out.reserve(m_rules.size());
    for (Rule *r : m_rules) {
        RuleView v;
        v.id = r->id;
        v.type = r->type;
        v.state = r->state;
        v.connections = r->byTunnel.size();
        for (Conn *conn : r->byTunnel) {
            v.bytesUp += conn->up;
            v.bytesDown += conn->down;
        }
        switch (r->type) {
        case Type::Local:
            v.listenText = endpoint(QStringLiteral("127.0.0.1"), r->listenPort);
            v.targetText = endpoint(r->targetHost, r->targetPort);
            break;
        case Type::Dynamic:
            v.listenText = endpoint(QStringLiteral("127.0.0.1"), r->listenPort);
            v.targetText = QStringLiteral("SOCKS5");
            break;
        case Type::Remote: {
            const QString bind = r->bindAddress.isEmpty() ? QStringLiteral("*") : r->bindAddress;
            v.listenText = QStringLiteral("远端 %1:%2").arg(bind).arg(r->boundPort != 0 ? r->boundPort : r->listenPort);
            v.targetText = QStringLiteral("本机 %1").arg(endpoint(r->targetHost, r->targetPort));
            break;
        }
        }
        out.append(v);
    }
    return out;
}

int SshTunnelManager::activeCount() const
{
    int count = 0;
    for (Rule *r : m_rules) {
        if (r->type == Type::Remote) {
            if (r->boundPort != 0)
                ++count;
        } else if (r->server != nullptr && r->server->isListening()) {
            ++count;
        }
    }
    return count;
}

void SshTunnelManager::onNewConnection(int ruleId)
{
    Rule *r = rule(ruleId);
    if (r == nullptr || r->server == nullptr)
        return;
    while (r->server->hasPendingConnections()) {
        QTcpSocket *socket = r->server->nextPendingConnection();
        if (socket == nullptr)
            break;
        socket->setParent(this);

        auto *conn = new Conn;
        conn->socket = socket;
        conn->ruleId = r->id;
        r->bySocket.insert(socket, conn);

        if (r->type == Type::Local) {
            conn->tunnelId = m_worker ? m_worker->openTunnel(r->targetHost, r->targetPort) : 0;
            if (conn->tunnelId != 0) {
                r->byTunnel.insert(conn->tunnelId, conn);
                m_connByTunnel.insert(conn->tunnelId, conn);
            }
        }
        // 动态代理：还没有 tunnelId，等 SOCKS CONNECT 解析出目标再说。

        connect(socket, &QTcpSocket::readyRead, this,
                [this, ruleId, socket]() { onSocketReadyRead(ruleId, socket); });
        connect(socket, &QTcpSocket::disconnected, this,
                [this, ruleId, socket]() { onSocketDisconnected(ruleId, socket); });
        emit changed();
    }
}

void SshTunnelManager::onSocketReadyRead(int ruleId, QTcpSocket *socket)
{
    Rule *r = rule(ruleId);
    Conn *conn = r != nullptr ? r->bySocket.value(socket) : nullptr;
    if (conn == nullptr)
        return;

    const QByteArray data = socket->readAll();
    if (data.isEmpty())
        return;
    conn->up += quint64(data.size());

    if (r->type == Type::Dynamic && conn->socksStage != 2) {
        conn->socksBuffer.append(data);
        processSocks(r, conn);
        return;
    }
    if (!conn->ready) {
        conn->pendingToRemote.append(data);
        return;
    }
    if (m_worker)
        m_worker->sendTunnelData(conn->tunnelId, data);
}

void SshTunnelManager::processSocks(Rule *r, Conn *conn)
{
    // 只支持"无认证 + CONNECT"，这是 SOCKS5 客户端（浏览器/curl/数据库工具）
    // 最常用、也几乎是唯一会用的组合。BIND/UDP ASSOCIATE 不支持——那需要
    // 服务端真的在远端 listen，跟我们这里转发一条 TCP 通道不是一回事。
    while (true) {
        if (conn->socksStage == 0) {
            if (conn->socksBuffer.size() < 2)
                return;
            if (quint8(conn->socksBuffer.at(0)) != 0x05) {
                conn->socket->disconnectFromHost();
                return;
            }
            const int methodCount = quint8(conn->socksBuffer.at(1));
            if (conn->socksBuffer.size() < 2 + methodCount)
                return;
            bool noAuth = false;
            for (int i = 0; i < methodCount; ++i) {
                if (quint8(conn->socksBuffer.at(2 + i)) == 0x00)
                    noAuth = true;
            }
            if (!noAuth) {
                conn->socket->write(QByteArray::fromHex("05ff"));
                conn->socket->disconnectFromHost();
                return;
            }
            conn->socksBuffer.remove(0, 2 + methodCount);
            conn->socket->write(QByteArray::fromHex("0500"));
            conn->socksStage = 1;
            continue;
        }

        if (conn->socksStage == 1) {
            if (conn->socksBuffer.size() < 4)
                return;
            if (quint8(conn->socksBuffer.at(0)) != 0x05 || quint8(conn->socksBuffer.at(1)) != 0x01) {
                // 只支持 CONNECT
                conn->socket->write(socksReply(0x07));
                conn->socket->disconnectFromHost();
                return;
            }

            const quint8 addressType = quint8(conn->socksBuffer.at(3));
            QString host;
            int offset = 4;
            if (addressType == 0x01) { // IPv4
                if (conn->socksBuffer.size() < 10)
                    return;
                host = QStringLiteral("%1.%2.%3.%4")
                           .arg(quint8(conn->socksBuffer.at(4)))
                           .arg(quint8(conn->socksBuffer.at(5)))
                           .arg(quint8(conn->socksBuffer.at(6)))
                           .arg(quint8(conn->socksBuffer.at(7)));
                offset = 8;
            } else if (addressType == 0x03) { // 域名
                if (conn->socksBuffer.size() < 5)
                    return;
                const int length = quint8(conn->socksBuffer.at(4));
                if (conn->socksBuffer.size() < 5 + length + 2)
                    return;
                host = QString::fromUtf8(conn->socksBuffer.mid(5, length));
                offset = 5 + length;
            } else if (addressType == 0x04) { // IPv6
                if (conn->socksBuffer.size() < 22)
                    return;
                Q_IPV6ADDR raw{};
                memcpy(raw.c, conn->socksBuffer.constData() + 4, 16);
                host = QHostAddress(raw).toString();
                offset = 20;
            } else {
                conn->socket->write(socksReply(0x08)); // address type not supported
                conn->socket->disconnectFromHost();
                return;
            }

            const quint16 port = quint16((quint8(conn->socksBuffer.at(offset)) << 8)
                                         | quint8(conn->socksBuffer.at(offset + 1)));
            const QByteArray extra = conn->socksBuffer.mid(offset + 2);
            conn->socksBuffer.clear();
            conn->socksStage = 2;

            if (!m_worker) {
                conn->socket->write(socksReply(0x01));
                conn->socket->disconnectFromHost();
                return;
            }
            conn->tunnelId = m_worker->openTunnel(host, port);
            conn->pendingToRemote = extra;
            if (conn->tunnelId != 0) {
                r->byTunnel.insert(conn->tunnelId, conn);
                m_connByTunnel.insert(conn->tunnelId, conn);
            }
            return;
        }

        // 已经进入数据阶段，剩下的字节按普通数据走。
        if (!conn->socksBuffer.isEmpty()) {
            conn->pendingToRemote.append(conn->socksBuffer);
            conn->socksBuffer.clear();
        }
        return;
    }
}

void SshTunnelManager::onSocketDisconnected(int ruleId, QTcpSocket *socket)
{
    Rule *r = rule(ruleId);
    Conn *conn = r != nullptr ? r->bySocket.value(socket) : nullptr;
    if (conn != nullptr)
        dropConn(r, conn, true);
}

void SshTunnelManager::attachSocket(Rule *r, QTcpSocket *socket, int tunnelId)
{
    auto *conn = new Conn;
    conn->socket = socket;
    conn->ruleId = r->id;
    conn->tunnelId = tunnelId;
    r->bySocket.insert(socket, conn);
    r->byTunnel.insert(tunnelId, conn);
    m_connByTunnel.insert(tunnelId, conn);

    const int ruleId = r->id;
    // 远程转发的本机连接：连上之前先把远端来的字节攒着。
    connect(socket, &QTcpSocket::connected, this, [this, ruleId, socket]() {
        Rule *rulePtr = rule(ruleId);
        Conn *c = rulePtr != nullptr ? rulePtr->bySocket.value(socket) : nullptr;
        if (c == nullptr)
            return;
        c->ready = true;
        if (!c->pendingToSocket.isEmpty()) {
            c->socket->write(c->pendingToSocket);
            c->pendingToSocket.clear();
        }
        emit changed();
    });
    connect(socket, &QTcpSocket::readyRead, this,
            [this, ruleId, socket]() { onSocketReadyRead(ruleId, socket); });
    connect(socket, &QTcpSocket::disconnected, this,
            [this, ruleId, socket]() { onSocketDisconnected(ruleId, socket); });
    connect(socket, &QAbstractSocket::errorOccurred, this, [this, ruleId, socket](QAbstractSocket::SocketError) {
        Rule *rulePtr = rule(ruleId);
        Conn *c = rulePtr != nullptr ? rulePtr->bySocket.value(socket) : nullptr;
        if (c != nullptr)
            dropConn(rulePtr, c, true);
    });
}

void SshTunnelManager::dropConn(Rule *r, Conn *conn, bool closeTunnel)
{
    if (conn == nullptr)
        return;
    if (conn->tunnelId != 0) {
        // 已经被清掉过一次（socket 断开和通道关闭两条路都会走到这里）。
        // tunnelId==0 的连接（SOCKS 握手还没完成就断了）不在这个表里，
        // 不能拿它当"已清理"的判断依据。
        if (m_connByTunnel.value(conn->tunnelId, nullptr) != conn)
            return;
        m_connByTunnel.remove(conn->tunnelId);
        if (r != nullptr)
            r->byTunnel.remove(conn->tunnelId);
        if (closeTunnel && m_worker)
            m_worker->closeTunnel(conn->tunnelId);
    }
    if (conn->socket != nullptr) {
        if (r != nullptr)
            r->bySocket.remove(conn->socket);
        conn->socket->disconnect(this);
        conn->socket->deleteLater();
    }
    delete conn;
    emit changed();
}

void SshTunnelManager::flushPending(Rule *, Conn *conn)
{
    if (conn == nullptr || !conn->ready)
        return;
    if (!conn->pendingToRemote.isEmpty() && m_worker && conn->tunnelId != 0) {
        m_worker->sendTunnelData(conn->tunnelId, conn->pendingToRemote);
        conn->pendingToRemote.clear();
    }
    if (!conn->pendingToSocket.isEmpty() && conn->socket != nullptr) {
        conn->socket->write(conn->pendingToSocket);
        conn->pendingToSocket.clear();
    }
}

void SshTunnelManager::handleTunnelOpened(int tunnelId)
{
    Conn *conn = m_connByTunnel.value(tunnelId, nullptr);
    if (conn == nullptr)
        return;
    conn->ready = true;
    Rule *r = rule(conn->ruleId);
    if (r != nullptr && r->type == Type::Dynamic && !conn->socksReplied) {
        conn->socksReplied = true;
        if (conn->socket != nullptr)
            conn->socket->write(socksReply(0x00));
    }
    flushPending(r, conn);
    emit changed();
}

void SshTunnelManager::handleTunnelFailed(int tunnelId, const QString &message)
{
    Conn *conn = m_connByTunnel.value(tunnelId, nullptr);
    if (conn == nullptr)
        return;
    Rule *r = rule(conn->ruleId);
    if (r != nullptr && r->type == Type::Dynamic && !conn->socksReplied && conn->socket != nullptr) {
        conn->socksReplied = true;
        conn->socket->write(socksReply(0x05));
        conn->socket->disconnectFromHost();
    }
    // 把失败原因挂到规则状态上，用户在隧道面板里能直接看到（下一个连接成功
    // 打开时会被覆盖回"监听中"）。
    if (r != nullptr)
        r->state = tr("失败：%1").arg(message);
    dropConn(r, conn, false);
}

void SshTunnelManager::handleTunnelData(int tunnelId, const QByteArray &data)
{
    Conn *conn = m_connByTunnel.value(tunnelId, nullptr);
    if (conn == nullptr) {
        if (m_worker)
            m_worker->closeTunnel(tunnelId);
        return;
    }
    conn->down += quint64(data.size());
    if (!conn->ready || conn->socket == nullptr) {
        conn->pendingToSocket.append(data);
        return;
    }
    conn->socket->write(data);
}

void SshTunnelManager::handleTunnelClosed(int tunnelId)
{
    Conn *conn = m_connByTunnel.value(tunnelId, nullptr);
    if (conn == nullptr)
        return;
    Rule *r = rule(conn->ruleId);
    dropConn(r, conn, false);
}

void SshTunnelManager::handleRemoteIncoming(int forwardId, int tunnelId)
{
    Rule *r = ruleForForward(forwardId);
    if (r == nullptr || !m_worker) {
        if (m_worker)
            m_worker->closeTunnel(tunnelId);
        return;
    }

    auto *socket = new QTcpSocket(this);
    attachSocket(r, socket, tunnelId);
    socket->connectToHost(r->targetHost, r->targetPort);
    emit changed();
}
