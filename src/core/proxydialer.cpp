#include "core/proxydialer.h"

#include <QAbstractSocket>
#include <QCoreApplication>
#include <QHostAddress>

#ifdef Q_OS_WIN
// Windows 版本还没写：那边的 socket 类型是 SOCKET（不是 int），要做成
// 跨平台得先把这个头文件的 API 改成句柄类型，见头文件里的说明。
ProxyDialResult dialThroughProxy(const ProxyConfig &, const QString &, const QString &, quint16, int)
{
    return {-1, QCoreApplication::translate("ProxyDialer", "Windows 上暂不支持通过代理连接")};
}
#else

#include <cerrno>
#include <cstring>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

// MSG_NOSIGNAL 是 Linux 的（用来避免对端先关时吃 SIGPIPE）；macOS 没有这个
// 标志，那边得用 SO_NOSIGPIPE。目标平台先 Linux、Windows 另写，这里留个零值
// 兜底就够。**必须放在 <sys/socket.h> 之后**：那个头里它是 enum 成员，先
// #define 会撞成"expected identifier before numeric constant"。
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace
{
// **这里不用自己的 tr() 简写**：本文件的文案全在自由函数里，没有 tr() 的对象
// 上下文，只能显式写 QCoreApplication::translate("ProxyDialer", ...)。包一层
// helper 看着短，但 lupdate 只提取**字面量**、不会展开 helper 的参数，结果
// 是整个文件的文案在 .ts 里一条都不出现、切到英文时原样显示中文（踩过）。
// 跟 tools/i18n/scope_tr.py 要解决的问题是同一个。
// 把 errno 翻成人能看懂的一句。只覆盖实际会遇到的那几个，其余原样带上
// strerror()——比硬编一个“未知错误”强。
QString errnoText(int err)
{
    switch (err) {
    case ECONNREFUSED:
        return QCoreApplication::translate("ProxyDialer", "连接被拒绝");
    case ETIMEDOUT:
        return QCoreApplication::translate("ProxyDialer", "连接超时");
    case ENETUNREACH:
        return QCoreApplication::translate("ProxyDialer", "网络不可达");
    case EHOSTUNREACH:
        return QCoreApplication::translate("ProxyDialer", "主机不可达");
    case EACCES:
    case EPERM:
    case EADDRNOTAVAIL:
        return QCoreApplication::translate("ProxyDialer", "本机不允许连出");
    default:
        return QString::fromLocal8Bit(strerror(err));
    }
}

bool sendAll(int fd, const char *data, int size)
{
    int sent = 0;
    while (sent < size) {
        const ssize_t n = ::send(fd, data + sent, static_cast<size_t>(size - sent), MSG_NOSIGNAL);
        if (n > 0) {
            sent += static_cast<int>(n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        return false; // 含 EAGAIN/EWOULDBLOCK——那就是收发超时到了
    }
    return true;
}

// 读满 size 字节。返回 false 表示超时/对端提前关闭/出错——调用方给的错误
// 信息由调用方自己组织（这里是"代理没按协议回话"这类）。
bool recvExact(int fd, char *data, int size)
{
    int got = 0;
    while (got < size) {
        const ssize_t n = ::recv(fd, data + got, static_cast<size_t>(size - got), 0);
        if (n > 0) {
            got += static_cast<int>(n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        return false;
    }
    return true;
}

// 握手阶段用超时版收发：设 SO_RCVTIMEO/SO_SNDTIMEO，走阻塞式 API。比给
// 每个 recv 都套一层 poll 简洁，而且这些字节量都很小。
bool setHandshakeTimeout(int fd, int timeoutMs)
{
    struct timeval tv;
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0 &&
           setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
}

void clearHandshakeTimeout(int fd)
{
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

// 连代理服务器本身。代理地址是用户填的 IP 或域名，这一步要用本地 DNS 解析
// （跟"目标主机"不一样，目标主机是交给代理解析的）。
int connectToProxyHost(const ProxyConfig &proxy, int timeoutMs, QString *error)
{
    addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *result = nullptr;
    const QByteArray host = proxy.host.trimmed().toUtf8();
    const QByteArray port = QByteArray::number(proxy.port);
    const int rc = ::getaddrinfo(host.constData(), port.constData(), &hints, &result);
    if (rc != 0 || result == nullptr) {
        *error = rc != 0
                     ? QCoreApplication::translate("ProxyDialer", "无法解析代理服务器地址：%1")
                           .arg(QString::fromLocal8Bit(gai_strerror(rc)))
                     : QCoreApplication::translate("ProxyDialer", "代理服务器地址没有可用的解析结果");
        return -1;
    }

    int lastErrno = 0;
    int fd = -1;
    for (addrinfo *ai = result; ai != nullptr; ai = ai->ai_next) {
        fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            lastErrno = errno;
            continue;
        }
        // 先非阻塞地连，用 poll 控超时；连上之后再切回阻塞，让后面的握手
        // 可以用 SO_RCVTIMEO 这套简单的写法。
        const int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int connected = ::connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (connected != 0 && errno == EINPROGRESS) {
            pollfd p = {fd, POLLOUT, 0};
            const int pr = ::poll(&p, 1, timeoutMs);
            if (pr == 0) {
                lastErrno = ETIMEDOUT;
                ::close(fd);
                fd = -1;
                continue;
            }
            if (pr < 0) {
                lastErrno = errno;
                ::close(fd);
                fd = -1;
                continue;
            }
            int soError = 0;
            socklen_t len = sizeof(soError);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soError, &len) != 0 || soError != 0) {
                lastErrno = soError != 0 ? soError : errno;
                ::close(fd);
                fd = -1;
                continue;
            }
            connected = 0;
        } else if (connected != 0) {
            lastErrno = errno;
            ::close(fd);
            fd = -1;
            continue;
        }
        fcntl(fd, F_SETFL, flags); // 切回阻塞
        break;
    }
    ::freeaddrinfo(result);

    if (fd < 0) {
        *error = QCoreApplication::translate("ProxyDialer", "连不上代理服务器 %1:%2（%3）")
                     .arg(proxy.host, QString::number(proxy.port),
                          errnoText(lastErrno != 0 ? lastErrno : ECONNREFUSED));
        return -1;
    }
    if (!setHandshakeTimeout(fd, timeoutMs)) {
        *error = QCoreApplication::translate("ProxyDialer", "无法设置代理握手的超时");
        ::close(fd);
        return -1;
    }
    return fd;
}

// ── SOCKS5（RFC 1928 + 认证 RFC 1929）──────────────────────────────────
ProxyDialResult dialSocks5(int fd, const ProxyConfig &proxy, const QString &password, const QString &targetHost,
                           quint16 targetPort)
{
    const QByteArray user = proxy.username.toUtf8();
    const QByteArray secret = password.toUtf8();

    // 1) 问候：有用户名密码就把"免认证"和"用户名密码"都提出来，让代理挑
    //    ——有的代理对所有人强制认证，多提一个 0x00 不会有害。
    QByteArray greeting;
    greeting.append(char(0x05));
    if (!user.isEmpty()) {
        greeting.append(char(0x02));
        greeting.append(char(0x00));
        greeting.append(char(0x02));
    } else {
        greeting.append(char(0x01));
        greeting.append(char(0x00));
    }
    if (!sendAll(fd, greeting.constData(), greeting.size()))
        return {-1, QCoreApplication::translate("ProxyDialer", "发 SOCKS5 问候给代理失败（网络中断或代理不应答）")};

    char methodReply[2] = {0, 0};
    if (!recvExact(fd, methodReply, 2) || static_cast<unsigned char>(methodReply[0]) != 0x05)
        return {-1, QCoreApplication::translate(
                        "ProxyDialer", "代理对 SOCKS5 问候的应答不合法（可能这个地址不是 SOCKS5 代理）")};

    const unsigned char method = static_cast<unsigned char>(methodReply[1]);
    if (method == 0xFF)
        return {-1, QCoreApplication::translate("ProxyDialer", "代理不接受任何可用的认证方式")};
    if (method == 0x02) {
        if (user.isEmpty())
            return {-1, QCoreApplication::translate(
                            "ProxyDialer", "代理要求用户名/密码认证，请在这条连接里填写代理用户名和密码")};
        // RFC 1929：VER(1) ULEN(1) UNAME PLEN(1) PASSWD
        QByteArray auth;
        auth.append(char(0x01));
        auth.append(static_cast<char>(user.size()));
        auth.append(user);
        auth.append(static_cast<char>(secret.size()));
        auth.append(secret);
        if (!sendAll(fd, auth.constData(), auth.size()))
            return {-1, QCoreApplication::translate("ProxyDialer", "发代理认证信息失败")};
        char authReply[2] = {0, 0};
        if (!recvExact(fd, authReply, 2))
            return {-1, QCoreApplication::translate("ProxyDialer", "代理没有回应认证结果")};
        if (authReply[1] != 0)
            return {-1, QCoreApplication::translate("ProxyDialer", "代理用户名或密码不正确")};
    } else if (method != 0x00) {
        return {-1, QCoreApplication::translate("ProxyDialer", "代理选择了不认识的认证方式（0x%1）")
                        .arg(QString::number(method, 16))};
    }

    // 2) 请求：CONNECT 到目标。域名走 ATYP=0x03 原样交给代理解析（内网名字
    //    本地解析不了也没关系）。
    QHostAddress literal;
    literal.setAddress(targetHost);
    QByteArray request;
    request.append(char(0x05));
    request.append(char(0x01)); // CONNECT
    request.append(char(0x00)); // 保留位
    if (literal.protocol() == QAbstractSocket::IPv4Protocol) {
        request.append(char(0x01));
        // **QHostAddress::toIPv4Address() 返回的是主机字节序**：127.0.0.1 得到
        // 0x7f000001，在小端机器内存里是 `01 00 00 7f`，直接 memcpy 进报文会把
        // 地址写反（实测过：假代理收到 "CONNECT 1.0.0.127"——目标是 IP 字面量时
        // 会连错地方）。必须转成网络序。下面 IPv6 那条不用转，Q_IPV6ADDR 本来
        // 就是按网络序存的（实测 ::1 得到 00...01）。
        const quint32 v4 = htonl(literal.toIPv4Address());
        request.append(QByteArray(reinterpret_cast<const char *>(&v4), 4));
    } else if (literal.protocol() == QAbstractSocket::IPv6Protocol) {
        request.append(char(0x04));
        const Q_IPV6ADDR v6 = literal.toIPv6Address();
        request.append(QByteArray(reinterpret_cast<const char *>(&v6), 16));
    } else {
        const QByteArray host = targetHost.toUtf8();
        if (host.isEmpty() || host.size() > 255)
            return {-1, QCoreApplication::translate("ProxyDialer", "目标主机名太长，SOCKS5 装不下")};
        request.append(char(0x03));
        request.append(static_cast<char>(host.size()));
        request.append(host);
    }
    request.append(char((targetPort >> 8) & 0xFF));
    request.append(char(targetPort & 0xFF));
    if (!sendAll(fd, request.constData(), request.size()))
        return {-1, QCoreApplication::translate("ProxyDialer", "发 SOCKS5 连接请求失败")};

    // 3) 应答：VER REP RSV ATYP BND.ADDR BND.PORT
    char head[4] = {0, 0, 0, 0};
    if (!recvExact(fd, head, 4) || static_cast<unsigned char>(head[0]) != 0x05)
        return {-1, QCoreApplication::translate("ProxyDialer", "代理对 SOCKS5 连接请求的应答不合法")};
    const int rep = static_cast<unsigned char>(head[1]);
    const int atyp = static_cast<unsigned char>(head[3]);
    int tailLen = 0;
    if (atyp == 0x01)
        tailLen = 4 + 2;
    else if (atyp == 0x04)
        tailLen = 16 + 2;
    else if (atyp == 0x03) {
        char len = 0;
        if (!recvExact(fd, &len, 1))
            return {-1, QCoreApplication::translate("ProxyDialer", "读取 SOCKS5 应答失败")};
        tailLen = static_cast<unsigned char>(len) + 2;
    } else {
        return {-1, QCoreApplication::translate("ProxyDialer", "代理返回了不认识的地址类型（0x%1）")
                        .arg(QString::number(atyp, 16))};
    }
    char tail[257];
    if (tailLen > 0 && !recvExact(fd, tail, tailLen))
        return {-1, QCoreApplication::translate("ProxyDialer", "读取 SOCKS5 应答失败")};

    switch (rep) {
    case 0x00:
        return {fd, QString()};
    case 0x01:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理报告一般性失败")};
    case 0x02:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理的规则不允许连到该目标")};
    case 0x03:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理报告网络不可达")};
    case 0x04:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理报告目标主机不可达")};
    case 0x05:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理报告目标端口连接被拒绝")};
    case 0x06:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理报告连接超时")};
    case 0x07:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理不支持 CONNECT 命令")};
    case 0x08:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理不支持这种地址类型")};
    default:
        return {-1, QCoreApplication::translate("ProxyDialer", "代理返回了未知错误码（0x%1）")
                        .arg(QString::number(rep, 16))};
    }
}

// ── HTTP CONNECT ───────────────────────────────────────────────────────
ProxyDialResult dialHttpConnect(int fd, const ProxyConfig &proxy, const QString &password,
                                const QString &targetHost, quint16 targetPort)
{
    // 目标字面量是 IPv6 时要写成 [addr]:port，不然冒号会跟端口分隔符混淆。
    QHostAddress literal;
    literal.setAddress(targetHost);
    QString authority = literal.protocol() == QAbstractSocket::IPv6Protocol
                            ? QStringLiteral("[%1]").arg(targetHost)
                            : targetHost;
    authority += QStringLiteral(":") + QString::number(targetPort);

    QByteArray request;
    request += "CONNECT " + authority.toUtf8() + " HTTP/1.1\r\n";
    request += "Host: " + authority.toUtf8() + "\r\n";
    if (!proxy.username.isEmpty()) {
        const QByteArray credentials = proxy.username.toUtf8() + ":" + password.toUtf8();
        request += "Proxy-Authorization: Basic " + credentials.toBase64() + "\r\n";
    }
    request += "\r\n";
    if (!sendAll(fd, request.constData(), request.size()))
        return {-1, QCoreApplication::translate("ProxyDialer", "发 HTTP CONNECT 请求给代理失败")};

    // 读应答头，直到空行。上限 8 KB——正常应答一两百字节，超出说明对面根本
    // 不是在讲 HTTP。
    QByteArray response;
    char buf[512];
    while (!response.contains("\r\n\r\n")) {
        if (response.size() > 8192)
            return {-1, QCoreApplication::translate("ProxyDialer", "代理的应答头过长，可能这个地址不是 HTTP 代理")};
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n > 0) {
            response.append(buf, static_cast<int>(n));
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return {-1, QCoreApplication::translate(
                            "ProxyDialer", "代理没有在超时时间内回应 HTTP CONNECT 请求")};
        return {-1, QCoreApplication::translate("ProxyDialer", "代理在应答 HTTP CONNECT 请求时关闭了连接")};
    }

    const QByteArray statusLine = response.left(response.indexOf("\r\n"));
    // 期望 "HTTP/1.x 200 ..."。只认 200——200 之外一律当失败，把状态行原样
    // 报出来让用户自己看（407 尤其常见）。
    const QList<QByteArray> parts = statusLine.split(' ');
    if (parts.size() < 2 || !parts.at(0).startsWith("HTTP/")) {
        return {-1, QCoreApplication::translate("ProxyDialer", "代理的应答不是 HTTP：%1")
                        .arg(QString::fromLatin1(statusLine.left(80)))};
    }
    const int status = parts.at(1).toInt();
    if (status == 200)
        return {fd, QString()};
    if (status == 407)
        return {-1, QCoreApplication::translate(
                        "ProxyDialer", "代理要求认证（407），请在这条连接里填写代理用户名和密码")};
    return {-1, QCoreApplication::translate("ProxyDialer", "代理拒绝了 CONNECT 请求：%1")
                    .arg(QString::fromLatin1(statusLine.left(120)))};
}
} // namespace

ProxyDialResult dialThroughProxy(const ProxyConfig &proxy, const QString &password, const QString &targetHost,
                                 quint16 targetPort, int timeoutMs)
{
    if (!proxy.isEnabled() || !proxy.isValid())
        return {-1, QCoreApplication::translate("ProxyDialer", "代理配置不完整（缺少类型、地址或端口）")};

    QString error;
    int fd = connectToProxyHost(proxy, timeoutMs, &error);
    if (fd < 0)
        return {-1, error};

    ProxyDialResult result = proxy.type == ProxyType::Socks5
                                ? dialSocks5(fd, proxy, password, targetHost, targetPort)
                                : dialHttpConnect(fd, proxy, password, targetHost, targetPort);
    if (!result.ok()) {
        ::close(fd);
        return result;
    }
    // 超时只属于握手阶段：留着的话会被 libssh 继承（它的 socket 就是这个
    // fd），表现为连接中间时不时报 EAGAIN/读超时。
    clearHandshakeTimeout(fd);
    return result;
}
#endif // Q_OS_WIN
