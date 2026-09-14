#include "core/proxydialer.h"

#include <QAbstractSocket>
#include <QCoreApplication>
#include <QHostAddress>

#include <cstring>

#ifdef Q_OS_WIN
// winsock2.h 必须在 windows.h 之前被包含(它自己会带进 windows.h)，否则会跟
// windows.h 默认带进来的老 winsock.h 定义冲突。
#include <winsock2.h>
#include <ws2tcpip.h>

#include <string>
#else
#include <cerrno>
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
#endif

namespace
{
// **这里不用自己的 tr() 简写**：本文件的文案全在自由函数里，没有 tr() 的对象
// 上下文，只能显式写 QCoreApplication::translate("ProxyDialer", ...)。包一层
// helper 看着短，但 lupdate 只提取**字面量**、不会展开 helper 的参数，结果
// 是整个文件的文案在 .ts 里一条都不出现、切到英文时原样显示中文（踩过）。
// 跟 tools/i18n/scope_tr.py 要解决的问题是同一个。

// ── 平台层 ──────────────────────────────────────────────────────────────
// 下面这一组函数是两个平台唯一不同的地方，签名完全一致。再往下的 SOCKS5 /
// HTTP CONNECT 握手只通过它们收发，两个平台共用一份——握手逻辑修 bug 不用
// 改两处。
//
//   errnoText(err)            把平台错误码翻成人能看懂的一句
//   sendAll / recvExact       带收发超时的阻塞式整块收发
//   recvSome                  收一次，区分"有数据 / 超时 / 对端关闭或出错"
//   setHandshakeTimeout       握手期间的收发超时；clearHandshakeTimeout 清掉
//   connectToProxyHost        解析 + 带超时地连上代理服务器本身
//   closeSocket               关句柄

enum class RecvStatus
{
    Data,
    TimedOut,
    Closed, // 对端关闭，或者其它出错
};

#ifdef Q_OS_WIN

// libssh 的 ssh_init() 和 Qt Network 各自都会调 WSAStartup，但不能指望调用顺序
// 刚好在我们前面。WSAStartup 是引用计数的，多调一次无害；进程生命周期内不配对
// WSACleanup，退出时由系统回收。
bool ensureWinsock()
{
    static const bool ok = []() {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}

QString errnoText(int err)
{
    switch (err) {
    case WSAECONNREFUSED:
        return QCoreApplication::translate("ProxyDialer", "连接被拒绝");
    case WSAETIMEDOUT:
        return QCoreApplication::translate("ProxyDialer", "连接超时");
    case WSAENETUNREACH:
        return QCoreApplication::translate("ProxyDialer", "网络不可达");
    case WSAEHOSTUNREACH:
        return QCoreApplication::translate("ProxyDialer", "主机不可达");
    case WSAEACCES:
    case WSAEADDRNOTAVAIL:
        return QCoreApplication::translate("ProxyDialer", "本机不允许连出");
    default: {
        // 其余交给系统给出本地化的描述(相当于 POSIX 那边的 strerror())。
        // 不用 gai_strerror：Windows 上那个不是线程安全的，而这里跑在工作线程。
        wchar_t *buffer = nullptr;
        const DWORD len = FormatMessageW(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
            DWORD(err), 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
        QString text = len != 0 ? QString::fromWCharArray(buffer, int(len)).trimmed() : QString::number(err);
        if (buffer)
            LocalFree(buffer);
        return text;
    }
    }
}

void closeSocket(ProxySocket s)
{
    ::closesocket(static_cast<SOCKET>(s));
}

bool sendAll(ProxySocket s, const char *data, int size)
{
    int sent = 0;
    while (sent < size) {
        const int n = ::send(static_cast<SOCKET>(s), data + sent, size - sent, 0);
        if (n > 0) {
            sent += n;
            continue;
        }
        if (n == SOCKET_ERROR && WSAGetLastError() == WSAEINTR)
            continue;
        return false; // 含 WSAETIMEDOUT——收发超时到了
    }
    return true;
}

bool recvExact(ProxySocket s, char *data, int size)
{
    int got = 0;
    while (got < size) {
        const int n = ::recv(static_cast<SOCKET>(s), data + got, size - got, 0);
        if (n > 0) {
            got += n;
            continue;
        }
        if (n == SOCKET_ERROR && WSAGetLastError() == WSAEINTR)
            continue;
        return false;
    }
    return true;
}

RecvStatus recvSome(ProxySocket s, char *buf, int size, int *got)
{
    for (;;) {
        const int n = ::recv(static_cast<SOCKET>(s), buf, size, 0);
        if (n > 0) {
            *got = n;
            return RecvStatus::Data;
        }
        if (n == 0)
            return RecvStatus::Closed;
        const int err = WSAGetLastError();
        if (err == WSAEINTR)
            continue;
        // 阻塞 socket 上 SO_RCVTIMEO 到期，Windows 报的是 WSAETIMEDOUT，不是
        // POSIX 那边的 EAGAIN/EWOULDBLOCK。
        if (err == WSAETIMEDOUT || err == WSAEWOULDBLOCK)
            return RecvStatus::TimedOut;
        return RecvStatus::Closed;
    }
}

// 握手阶段用超时版收发。Windows 的 SO_RCVTIMEO/SO_SNDTIMEO 收的是 DWORD 毫秒，
// 不是 POSIX 那边的 struct timeval——照搬 timeval 的话超时值会被读成错的数。
bool setHandshakeTimeout(ProxySocket s, int timeoutMs)
{
    const DWORD tv = DWORD(timeoutMs);
    return setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&tv),
                      sizeof(tv)) == 0 &&
           setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&tv),
                      sizeof(tv)) == 0;
}

void clearHandshakeTimeout(ProxySocket s)
{
    const DWORD tv = 0;
    setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&tv), sizeof(tv));
    setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&tv), sizeof(tv));
}

// 连代理服务器本身。代理地址是用户填的 IP 或域名，这一步要用本地 DNS 解析
// （跟"目标主机"不一样，目标主机是交给代理解析的）。
ProxySocket connectToProxyHost(const ProxyConfig &proxy, int timeoutMs, QString *error)
{
    // 宽字符版：代理地址填的是国际化域名时，ANSI 版 getaddrinfo 会按本地代码页转换。
    ADDRINFOW hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    ADDRINFOW *result = nullptr;
    const std::wstring host = proxy.host.trimmed().toStdWString();
    const std::wstring port = std::to_wstring(proxy.port);
    const int rc = GetAddrInfoW(host.c_str(), port.c_str(), &hints, &result);
    if (rc != 0 || result == nullptr) {
        *error = rc != 0 ? QCoreApplication::translate("ProxyDialer", "无法解析代理服务器地址：%1").arg(errnoText(rc))
                         : QCoreApplication::translate("ProxyDialer", "代理服务器地址没有可用的解析结果");
        return -1;
    }

    int lastError = 0;
    SOCKET s = INVALID_SOCKET;
    for (ADDRINFOW *ai = result; ai != nullptr; ai = ai->ai_next) {
        s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) {
            lastError = WSAGetLastError();
            continue;
        }
        // 先非阻塞地连，用 select 控超时；连上之后再切回阻塞，让后面的握手
        // 可以用 SO_RCVTIMEO 这套简单的写法。
        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        int connected = ::connect(s, ai->ai_addr, int(ai->ai_addrlen));
        if (connected == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            // 两个跟 POSIX 不一样的地方：
            //   1. 非阻塞 connect **失败**时，select 把它报在"异常集"里，不是"可写集"——
            //      只看可写集的话，连接被拒绝会一直等到超时才返回；
            //   2. 不用 WSAPoll：它在较早的 Windows 10 上有个已知 bug，连接失败时
            //      不报告任何事件。
            fd_set writable;
            fd_set failed;
            FD_ZERO(&writable);
            FD_ZERO(&failed);
            FD_SET(s, &writable);
            FD_SET(s, &failed);
            timeval tv;
            tv.tv_sec = timeoutMs / 1000;
            tv.tv_usec = (timeoutMs % 1000) * 1000;
            const int sr = ::select(0, nullptr, &writable, &failed, &tv);
            if (sr == 0) {
                lastError = WSAETIMEDOUT;
                ::closesocket(s);
                s = INVALID_SOCKET;
                continue;
            }
            if (sr == SOCKET_ERROR) {
                lastError = WSAGetLastError();
                ::closesocket(s);
                s = INVALID_SOCKET;
                continue;
            }
            if (FD_ISSET(s, &failed)) {
                int soError = 0;
                int len = sizeof(soError);
                getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&soError), &len);
                lastError = soError != 0 ? soError : WSAECONNREFUSED;
                ::closesocket(s);
                s = INVALID_SOCKET;
                continue;
            }
            connected = 0;
        } else if (connected == SOCKET_ERROR) {
            lastError = WSAGetLastError();
            ::closesocket(s);
            s = INVALID_SOCKET;
            continue;
        }
        nonBlocking = 0;
        ioctlsocket(s, FIONBIO, &nonBlocking); // 切回阻塞
        break;
    }
    FreeAddrInfoW(result);

    if (s == INVALID_SOCKET) {
        *error = QCoreApplication::translate("ProxyDialer", "连不上代理服务器 %1:%2（%3）")
                     .arg(proxy.host, QString::number(proxy.port),
                          errnoText(lastError != 0 ? lastError : WSAECONNREFUSED));
        return -1;
    }
    const ProxySocket handle = static_cast<ProxySocket>(s);
    if (!setHandshakeTimeout(handle, timeoutMs)) {
        *error = QCoreApplication::translate("ProxyDialer", "无法设置代理握手的超时");
        ::closesocket(s);
        return -1;
    }
    return handle;
}

#else // POSIX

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

void closeSocket(ProxySocket fd)
{
    ::close(fd);
}

bool sendAll(ProxySocket fd, const char *data, int size)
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
bool recvExact(ProxySocket fd, char *data, int size)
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

RecvStatus recvSome(ProxySocket fd, char *buf, int size, int *got)
{
    for (;;) {
        const ssize_t n = ::recv(fd, buf, static_cast<size_t>(size), 0);
        if (n > 0) {
            *got = static_cast<int>(n);
            return RecvStatus::Data;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return RecvStatus::TimedOut;
        return RecvStatus::Closed;
    }
}

// 握手阶段用超时版收发：设 SO_RCVTIMEO/SO_SNDTIMEO，走阻塞式 API。比给
// 每个 recv 都套一层 poll 简洁，而且这些字节量都很小。
bool setHandshakeTimeout(ProxySocket fd, int timeoutMs)
{
    struct timeval tv;
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0 &&
           setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
}

void clearHandshakeTimeout(ProxySocket fd)
{
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

// 连代理服务器本身。代理地址是用户填的 IP 或域名，这一步要用本地 DNS 解析
// （跟"目标主机"不一样，目标主机是交给代理解析的）。
ProxySocket connectToProxyHost(const ProxyConfig &proxy, int timeoutMs, QString *error)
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

#endif // 平台层

// ── SOCKS5（RFC 1928 + 认证 RFC 1929）──────────────────────────────────
ProxyDialResult dialSocks5(ProxySocket fd, const ProxyConfig &proxy, const QString &password,
                           const QString &targetHost, quint16 targetPort)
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
ProxyDialResult dialHttpConnect(ProxySocket fd, const ProxyConfig &proxy, const QString &password,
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
        int got = 0;
        switch (recvSome(fd, buf, sizeof(buf), &got)) {
        case RecvStatus::Data:
            response.append(buf, got);
            continue;
        case RecvStatus::TimedOut:
            return {-1, QCoreApplication::translate(
                            "ProxyDialer", "代理没有在超时时间内回应 HTTP CONNECT 请求")};
        case RecvStatus::Closed:
            return {-1, QCoreApplication::translate("ProxyDialer", "代理在应答 HTTP CONNECT 请求时关闭了连接")};
        }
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
#ifdef Q_OS_WIN
    if (!ensureWinsock())
        return {-1, QCoreApplication::translate("ProxyDialer", "Windows 网络组件初始化失败（WSAStartup）")};
#endif
    if (!proxy.isEnabled() || !proxy.isValid())
        return {-1, QCoreApplication::translate("ProxyDialer", "代理配置不完整（缺少类型、地址或端口）")};

    QString error;
    const ProxySocket fd = connectToProxyHost(proxy, timeoutMs, &error);
    if (fd < 0)
        return {-1, error};

    ProxyDialResult result = proxy.type == ProxyType::Socks5
                                ? dialSocks5(fd, proxy, password, targetHost, targetPort)
                                : dialHttpConnect(fd, proxy, password, targetHost, targetPort);
    if (!result.ok()) {
        closeSocket(fd);
        return result;
    }
    // 超时只属于握手阶段：留着的话会被 libssh 继承（它的 socket 就是这个
    // fd），表现为连接中间时不时报 EAGAIN/读超时。
    clearHandshakeTimeout(fd);
    return result;
}
