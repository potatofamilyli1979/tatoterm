#include "vnc/vncrelay.h"

#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>

#include <atomic>
#include <cstring>
#include <thread>

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#endif

// 中继线程和 VncRelay 对象共享的状态。线程持有一份 shared_ptr，所以
// VncRelay 析构之后线程还能安全地跑完（不会再碰对象本身）。
struct VncRelay::State
{
    std::atomic<bool> stop{false};
    mutable QMutex mutex;
    QString error;

    void setError(const QString &text)
    {
        QMutexLocker locker(&mutex);
        error = text;
    }

    QString lastError() const
    {
        QMutexLocker locker(&mutex);
        return error;
    }
};

namespace
{
// 这个文件里的文案都用最外层的 QCoreApplication::translate("VncRelay", ...)
// 写——包一层自己的 tr() helper 看着短，但 lupdate 只提取**字面量**、不会
// 展开 helper 的参数，整个文件的文案在 .ts 里会一条都不出现（踩过，见
// tools/i18n/README.md）。

// ---------------------------------------------------------------------------
// 平台层：下面的中继逻辑只通过这几个函数碰 socket。句柄统一存成 ProxySocket
// （Windows 上 qintptr，POSIX 上 int，失败都是 -1，见 core/proxydialer.h）。
// ---------------------------------------------------------------------------
#ifdef Q_OS_WIN
using NativeSocket = SOCKET;
using SockLen = int;

NativeSocket nativeSocket(ProxySocket s)
{
    return static_cast<NativeSocket>(s);
}

// 监听口是在 dialThroughProxy()（它自己会调 WSAStartup）之前建的，这里得自己
// 保证一次。WSAStartup 引用计数，多调无害，进程内不配对 WSACleanup。
bool ensureWinsock()
{
    static const bool ok = []() {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}

QString socketErrorText()
{
    const int err = WSAGetLastError();
    wchar_t *buffer = nullptr;
    const DWORD len =
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr, DWORD(err), 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    QString text = len != 0 ? QString::fromWCharArray(buffer, int(len)).trimmed() : QString::number(err);
    if (buffer)
        LocalFree(buffer);
    return text;
}

void closeSocket(ProxySocket s)
{
    ::closesocket(nativeSocket(s));
}

// 监听口的地址选项。**Windows 上不能照搬 SO_REUSEADDR**：它在 Windows 上的语义
// 是"允许别的 socket 抢绑同一个端口"，本机任何进程都能借此劫持中继口。端口本来
// 就是系统随机分配的，这里要的反而是 SO_EXCLUSIVEADDRUSE（独占）。
void setListenAddressOption(ProxySocket s)
{
    int one = 1;
    setsockopt(nativeSocket(s), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&one),
               sizeof(one));
}

// 带部分写处理的发送。Windows 没有 SIGPIPE，不需要 MSG_NOSIGNAL。
bool sendAll(ProxySocket s, const char *data, int size)
{
    int sent = 0;
    while (sent < size) {
        const int n = ::send(nativeSocket(s), data + sent, size - sent, 0);
        if (n <= 0)
            return false;
        sent += n;
    }
    return true;
}

int recvSome(ProxySocket s, char *buf, int size)
{
    return ::recv(nativeSocket(s), buf, size, 0);
}

// 等 count 个 socket 里任一可读（监听口可读 = 有连接可 accept；对端关闭或出错
// 也算可读，随后的 recv 会返回 0/-1）。返回值同 select：>0 有事件，0 超时，<0 出错。
// 用 select 不用 WSAPoll，理由同 core/proxydialer.cpp。
int waitReadable(const ProxySocket *sockets, bool *readable, int count, int timeoutMs)
{
    fd_set set;
    FD_ZERO(&set);
    for (int i = 0; i < count; ++i)
        FD_SET(nativeSocket(sockets[i]), &set);
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    const int r = ::select(0, &set, nullptr, nullptr, &tv); // 第一个参数 Windows 上忽略
    for (int i = 0; i < count; ++i)
        readable[i] = r > 0 && FD_ISSET(nativeSocket(sockets[i]), &set);
    return r;
}
#else
using NativeSocket = int;
using SockLen = socklen_t;

NativeSocket nativeSocket(ProxySocket s)
{
    return s;
}

bool ensureWinsock()
{
    return true;
}

QString socketErrorText()
{
    return QString::fromLocal8Bit(strerror(errno));
}

void closeSocket(ProxySocket fd)
{
    ::close(fd);
}

void setListenAddressOption(ProxySocket fd)
{
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
}

// 带部分写处理的发送。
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
        return false;
    }
    return true;
}

int recvSome(ProxySocket fd, char *buf, int size)
{
    return static_cast<int>(::recv(fd, buf, static_cast<size_t>(size), 0));
}

// 见 Windows 版的注释。POLLHUP/POLLERR 也算可读，交给随后的 recv 去区分。
int waitReadable(const ProxySocket *sockets, bool *readable, int count, int timeoutMs)
{
    pollfd fds[2];
    for (int i = 0; i < count; ++i)
        fds[i] = {sockets[i], POLLIN, 0};
    const int r = ::poll(fds, static_cast<nfds_t>(count), timeoutMs);
    for (int i = 0; i < count; ++i)
        readable[i] = r > 0 && (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) != 0;
    return r;
}
#endif
} // namespace

void VncRelay::relayLoop(std::shared_ptr<State> state, ProxyConfig proxy, QString proxyPassword,
                         QString targetHost, quint16 targetPort, ProxySocket listenFd)
{
    // 1) 等 libvncclient 连上本机中继。它就在隔壁线程里、马上就要连，但用户
    //    也可能在这中间点了"关掉 tab"，所以按 200ms 一轮检查停止标志。
    ProxySocket clientFd = -1;
    for (int waited = 0; waited < 30000 && !state->stop.load(); waited += 200) {
        bool readable = false;
        if (waitReadable(&listenFd, &readable, 1, 200) <= 0 || !readable)
            continue;
        clientFd = static_cast<ProxySocket>(::accept(nativeSocket(listenFd), nullptr, nullptr));
        break;
    }
    // 只接受这一条连接：连上之后就不该再有别人能连进来（RFB 单连接）。
    closeSocket(listenFd);
    listenFd = -1;
    if (clientFd < 0) {
        if (!state->stop.load())
            state->setError(QCoreApplication::translate("VncRelay", "本机中继在 30 秒内没有等到 VNC 客户端连接"));
        return;
    }

    // 2) 经代理连真正的目标。这一步是阻塞的（最多 dialThroughProxy 自己的
    //    超时），所以连同下面的搬字节一起放在这个线程里，不碰 GUI 线程。
    const ProxyDialResult dial = dialThroughProxy(proxy, proxyPassword, targetHost, targetPort);
    if (!dial.ok()) {
        // 失败原因留给调用方：libvncclient 那边只会看到"连接被关闭"，
        // 真正有用的信息（代理认证失败/目标不可达）在这里。
        state->setError(dial.error);
        closeSocket(clientFd);
        return;
    }
    if (state->stop.load()) {
        closeSocket(dial.fd);
        closeSocket(clientFd);
        return;
    }

    // 3) 双向搬字节，直到任一方向关闭或收到停止请求。
    const ProxySocket sockets[2] = {clientFd, dial.fd};
    char buf[16 * 1024];
    for (;;) {
        if (state->stop.load())
            break;
        bool readable[2] = {false, false};
        if (waitReadable(sockets, readable, 2, 200) <= 0)
            continue;
        bool done = false;
        for (int i = 0; i < 2 && !done; ++i) {
            if (!readable[i])
                continue;
            const ProxySocket from = sockets[i];
            const ProxySocket to = sockets[1 - i];
            const int n = recvSome(from, buf, sizeof(buf));
            if (n <= 0) {
                done = true; // 对端关闭或出错：RFB 是单条连接，一边断了整条就断
                break;
            }
            if (!sendAll(to, buf, n)) {
                done = true;
                break;
            }
        }
        if (done)
            break;
    }
    closeSocket(dial.fd);
    closeSocket(clientFd);
}

VncRelay::VncRelay() = default;

VncRelay::~VncRelay()
{
    stop();
}

quint16 VncRelay::start(const ProxyConfig &proxy, const QString &proxyPassword, const QString &targetHost,
                        quint16 targetPort)
{
    // 同一个对象被复用（重连）时，先把上一轮停掉。
    stop();
    m_state = std::make_shared<State>();

    if (!proxy.isEnabled() || !proxy.isValid()) {
        m_state->setError(QCoreApplication::translate("VncRelay", "代理配置不完整（缺少类型、地址或端口）"));
        return 0;
    }
    if (!ensureWinsock()) {
        m_state->setError(QCoreApplication::translate("VncRelay", "Windows 网络组件初始化失败（WSAStartup）"));
        return 0;
    }

    const ProxySocket listenFd = static_cast<ProxySocket>(::socket(AF_INET, SOCK_STREAM, 0));
    if (listenFd < 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "无法创建本机中继的监听 socket"));
        return 0;
    }
    setListenAddressOption(listenFd);
    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    // 只监听回环：中继是给本进程的 libvncclient 用的，不该让局域网里任何人
    // 都能借它当跳板。
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0; // 端口交给内核分配
    if (::bind(nativeSocket(listenFd), reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "无法绑定本机中继的监听地址（%1）")
                              .arg(socketErrorText()));
        closeSocket(listenFd);
        return 0;
    }
    if (::listen(nativeSocket(listenFd), 1) != 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "本机中继 listen 失败"));
        closeSocket(listenFd);
        return 0;
    }
    SockLen len = sizeof(addr);
    if (getsockname(nativeSocket(listenFd), reinterpret_cast<sockaddr *>(&addr), &len) != 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "无法取得本机中继的端口"));
        closeSocket(listenFd);
        return 0;
    }

    const auto state = m_state;
    std::thread([state, proxy, proxyPassword, targetHost, targetPort, listenFd]() {
        relayLoop(state, proxy, proxyPassword, targetHost, targetPort, listenFd);
    }).detach();
    return ntohs(addr.sin_port);
}

QString VncRelay::lastError() const
{
    return m_state ? m_state->lastError() : QString();
}

void VncRelay::stop()
{
    if (m_state)
        m_state->stop.store(true);
    // 线程自己负责关掉它手上的 socket（listen/client/代理那两条）；这里只置
    // 标志，不跨线程 close——那会让另一个线程正在用的句柄突然失效，比等它
    // 自己醒（最多 200ms）麻烦得多。
}
