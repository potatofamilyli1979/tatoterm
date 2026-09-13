#pragma once

// 单元测试用的「假同步服务端」——一个 QTcpServer，只实现客户端同步链会碰到的那几个
// 端点，返回最小的合法 JSON。profile_refresh.cpp 与 sync_refresh.cpp 共用这一份，
// 免得两处各写一遍（也是它们之间唯一的共享代码）。
//
// 用法：改 FakeSyncServer 上那几个公开数据成员 = 模拟"网页 / 另一台设备上改了"，
// 然后 client.syncNow()（或 refreshProfile()），再断言本地 store / 界面跟着变了。
//
// 注意：写测试时必须先 `QNetworkProxy::setApplicationProxy(NoProxy)`——这台机器上
// 有系统代理，不禁掉的话发给 127.0.0.1 假服务端的请求会被代理吞掉，表现为"一条
// 请求都没到"（见 tools/unit-tests/README.md）。
#include <QByteArray>
#include <QBuffer>
#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>

class FakeSyncServer : public QObject
{
public:
    FakeSyncServer()
    {
        // 32x32 纯色 PNG——用来区分"这是第几张头像"。服务端换头像是覆盖同名文件
        // （URL 不变），所以只能靠颜色分辨客户端到底有没有重新下载。
        avatarPng = makePng(Qt::red);
    }

    // ---- 可变远端数据：改这些就相当于"服务端上的东西变了" ----
    QString nickname = QStringLiteral("旧昵称");
    QByteArray avatarPng;
    QJsonArray groups;      // GET /api/sync/pull 的 groups/tags/profiles
    QJsonArray tags;
    QJsonArray profiles;
    QJsonArray kbDocuments; // GET /api/kb/pull 的 documents/attachments
    QJsonArray kbAttachments;
    QJsonArray teams;       // GET /api/teams/pull 的 teams/memberships/messages
    QJsonArray memberships;
    QJsonArray messages;

    // /api/sync/push/ 要拒收哪些 profile id——模拟服务端那边的"这个 id 属于
    // 别的账号"（客户端换过账号时本地会留着上一个账号分配的 UUID）。
    QStringList rejectedProfileIds;

    // ---- 计数（断言用）----
    int meRequests = 0;      // /api/me/ 被请求了几次——"有没有重新拉"看它
    int avatarRequests = 0;  // 头像图下载了几次
    int refreshRequests = 0; // 换过几次 access token

    bool listen()
    {
        connect(&m_server, &QTcpServer::newConnection, this, &FakeSyncServer::handleConnections);
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QString baseUrl() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort());
    }

    // 模拟 access token 过期：从这一刻起旧的 Bearer 全部 401，刷新端点会发一个
    // 新的出来（客户端换到新的之后其它端点又都正常）。
    void expireAccessToken() { m_expectedAccess = QStringLiteral("access-2"); }

    // 服务端时间：同步链用它当水位线，必须是 ISO8601（带毫秒）。
    static QString isoNow() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }

    // "几秒之前"的 ISO 时间——构造 pull payload 时用它：远端数据的时间戳必须早于
    // 本轮 pull 的 server_time，否则刚拉下来的东西会被当成"本地待推送"又推回去。
    static QString isoSecondsAgo(int seconds)
    {
        return QDateTime::currentDateTimeUtc().addSecs(-seconds).toString(Qt::ISODateWithMs);
    }

    // 收到过哪些请求（"METHOD /path" → 次数）——排查"一条都没到 / 路径不对"用。
    QString dumpRequestLog() const
    {
        QString out;
        for (auto it = m_requestLog.cbegin(); it != m_requestLog.cend(); ++it)
            out += QStringLiteral("  %1 ×%2\n").arg(it.key()).arg(it.value());
        return out;
    }

    int requests(const QString &methodAndPath) const { return m_requestLog.value(methodAndPath); }

    static QByteArray makePng(const QColor &color)
    {
        QImage image(32, 32, QImage::Format_ARGB32);
        image.fill(color);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return bytes;
    }

private:
    static QByteArray body(const QJsonObject &object)
    {
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }

    void handleConnections()
    {
        while (QTcpSocket *socket = m_server.nextPendingConnection()) {
            m_pending.insert(socket, QByteArray());
            connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { readRequest(socket); });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
                m_pending.remove(socket);
                socket->deleteLater();
            });
        }
    }

    void readRequest(QTcpSocket *socket)
    {
        QByteArray &buffer = m_pending[socket];
        buffer += socket->readAll();

        const int headEnd = buffer.indexOf("\r\n\r\n");
        if (headEnd < 0)
            return; // 请求头还没收全
        const QByteArray head = buffer.left(headEnd);
        int contentLength = 0;
        const QList<QByteArray> lines = head.split('\n');
        for (const QByteArray &line : lines) {
            const QByteArray trimmed = line.trimmed();
            if (trimmed.toLower().startsWith("content-length:"))
                contentLength = trimmed.mid(trimmed.indexOf(':') + 1).trimmed().toInt();
        }
        if (buffer.size() < headEnd + 4 + contentLength)
            return; // 请求体还没收全（POST 都带 JSON body）

        // 请求行：METHOD PATH HTTP/1.1
        const QList<QByteArray> requestLine = lines.value(0).trimmed().simplified().split(' ');
        const QByteArray method = requestLine.value(0);
        QByteArray path = requestLine.value(1);
        // 去掉 query（pull 会带 since=）——注意只有真找到 '?' 才截，
        // QByteArray::left(-1) 会得到一个空数组（踩过：路径全空、全都 401/404）。
        const int queryAt = path.indexOf('?');
        if (queryAt >= 0)
            path = path.left(queryAt);
        QByteArray auth;
        for (const QByteArray &line : lines) {
            const QByteArray trimmed = line.trimmed();
            if (trimmed.toLower().startsWith("authorization:"))
                auth = trimmed.mid(trimmed.indexOf(':') + 1).trimmed();
        }
        respond(socket, method, QString::fromLatin1(path), QString::fromLatin1(auth),
                buffer.mid(headEnd + 4, contentLength));
    }

    void respond(QTcpSocket *socket, const QByteArray &method, const QString &path, const QString &auth,
                 const QByteArray &requestBody)
    {
        const QString key = QString::fromLatin1(method) + QLatin1Char(' ') + path;
        ++m_requestLog[key];

        // 登录端点与 /media/（头像图，服务端是公开的静态文件）不需要 Bearer；
        // 其它端点都要求"当前有效的"那一个——不然模拟不了 token 过期。
        const bool needsAuth =
            !path.startsWith(QStringLiteral("/api/auth/")) && !path.startsWith(QStringLiteral("/media/"));
        if (needsAuth && auth != QStringLiteral("Bearer %1").arg(m_expectedAccess)) {
            send(socket, 401, Json, body({{QStringLiteral("detail"), QStringLiteral("认证信息无效或已过期")}}));
            return;
        }

        if (method == "POST" && path == QStringLiteral("/api/auth/token/")) {
            send(socket, 200, Json,
                 body({{QStringLiteral("access"), m_expectedAccess},
                       {QStringLiteral("refresh"), QStringLiteral("refresh-1")}}));
            return;
        }
        if (method == "POST" && path == QStringLiteral("/api/auth/token/refresh/")) {
            ++refreshRequests;
            send(socket, 200, Json, body({{QStringLiteral("access"), m_expectedAccess}}));
            return;
        }
        if (method == "GET" && path == QStringLiteral("/api/me/")) {
            ++meRequests;
            send(socket, 200, Json,
                 body({{QStringLiteral("id"), 7},
                       {QStringLiteral("email"), QStringLiteral("me@example.com")},
                       {QStringLiteral("nickname"), nickname},
                       // 头像 URL **固定不变**：服务端换头像是覆盖同名文件。
                       {QStringLiteral("avatar"), QStringLiteral("%1/media/avatar.png").arg(baseUrl())}}));
            return;
        }
        if (method == "GET" && path == QStringLiteral("/media/avatar.png")) {
            ++avatarRequests;
            send(socket, 200, QStringLiteral("image/png"), avatarPng);
            return;
        }
        if (method == "POST" && path == QStringLiteral("/api/devices/heartbeat/")) {
            send(socket, 200, Json, body({{QStringLiteral("revoked"), false}}));
            return;
        }
        if (method == "GET" && path == QStringLiteral("/api/sync/pull/")) {
            send(socket, 200, Json,
                 body({{QStringLiteral("server_time"), isoNow()},
                       {QStringLiteral("groups"), groups},
                       {QStringLiteral("tags"), tags},
                       {QStringLiteral("profiles"), profiles}}));
            return;
        }
        if (method == "POST" && path == QStringLiteral("/api/sync/push/")) {
            // 真服务端会把每条收下的记录盖个"现在"的 updated_at 回进 applied，
            // 也会把拒收的（id 属于别的账号）丢进 rejected——这里照做，否则
            // sync_refresh.cpp 里"客户端有没有按服务端给的 id 回写本地 server_id"
            // 和"收到 rejected 后有没有自愈"这两件事根本测不了。
            const QJsonObject sent = QJsonDocument::fromJson(requestBody).object();
            QJsonArray appliedProfiles;
            QJsonArray rejectedProfiles;
            for (const QJsonValue &v : sent.value(QStringLiteral("profiles")).toArray()) {
                const QJsonObject item = v.toObject();
                const QString id = item.value(QStringLiteral("id")).toString();
                if (rejectedProfileIds.contains(id)) {
                    rejectedProfiles.append(QJsonObject{
                        {QStringLiteral("id"), id},
                        {QStringLiteral("reason"), QStringLiteral("id belongs to another account")}});
                    continue;
                }
                QJsonObject echo = item;
                echo[QStringLiteral("updated_at")] = isoNow();
                appliedProfiles.append(echo);
            }
            send(socket, 200, Json,
                 body({{QStringLiteral("server_time"), isoNow()},
                       {QStringLiteral("applied"),
                        QJsonObject{{QStringLiteral("profiles"), appliedProfiles}}},
                       {QStringLiteral("conflicts"), QJsonObject()},
                       {QStringLiteral("rejected"),
                        QJsonObject{{QStringLiteral("profiles"), rejectedProfiles}}}}));
            return;
        }
        if (method == "GET" && path == QStringLiteral("/api/kb/pull/")) {
            send(socket, 200, Json,
                 body({{QStringLiteral("server_time"), isoNow()},
                       {QStringLiteral("documents"), kbDocuments},
                       {QStringLiteral("attachments"), kbAttachments}}));
            return;
        }
        if (method == "POST" && path == QStringLiteral("/api/kb/push/")) {
            send(socket, 200, Json,
                 body({{QStringLiteral("server_time"), isoNow()},
                       {QStringLiteral("applied"), QJsonObject()},
                       {QStringLiteral("conflicts"), QJsonObject()}}));
            return;
        }
        if (method == "GET" && path == QStringLiteral("/api/teams/pull/")) {
            send(socket, 200, Json,
                 body({{QStringLiteral("server_time"), isoNow()},
                       {QStringLiteral("teams"), teams},
                       {QStringLiteral("memberships"), memberships},
                       {QStringLiteral("messages"), messages}}));
            return;
        }
        if (method == "POST" && path == QStringLiteral("/api/teams/push/")) {
            send(socket, 200, Json,
                 body({{QStringLiteral("applied"), QJsonObject()},
                       {QStringLiteral("conflicts"), QJsonObject()},
                       {QStringLiteral("rejected"), QJsonObject()}}));
            return;
        }
        send(socket, 404, Json, body({{QStringLiteral("detail"), QStringLiteral("没实现的端点：") + path}}));
    }

    static void send(QTcpSocket *socket, int status, const QString &contentType, const QByteArray &payload)
    {
        QByteArray response;
        response += "HTTP/1.1 " + QByteArray::number(status) + (status == 200 ? " OK" : " Error") + "\r\n";
        response += "Content-Type: " + contentType.toUtf8() + "\r\n";
        response += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n";
        response += "Connection: close\r\n\r\n";
        response += payload;
        socket->write(response);
        socket->flush();
        socket->disconnectFromHost();
    }

    static constexpr const char *Json = "application/json";

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_pending; // 每个连接收到的字节（按 Content-Length 等齐再处理）
    QHash<QString, int> m_requestLog;
    QString m_expectedAccess = QStringLiteral("access-1");
};
