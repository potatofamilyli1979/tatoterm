#include "vnc/vncrelay.h"

#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>

#include <atomic>
#include <thread>

#ifdef Q_OS_WIN
// 跟 core/proxydialer.cpp 一样的处理：Windows 上 socket 类型不是 int，这块要
// 另写一份 WinSock 版本，现在明确报不支持而不是装作能用。
VncRelay::VncRelay() = default;
VncRelay::~VncRelay() = default;

quint16 VncRelay::start(const ProxyConfig &, const QString &, const QString &, quint16)
{
    return 0;
}

QString VncRelay::lastError() const
{
    return QCoreApplication::translate("VncRelay", "Windows 上暂不支持通过代理连接");
}

void VncRelay::stop() {}
#else

#include "core/proxydialer.h"

#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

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

// 带部分写处理的发送。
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
        return false;
    }
    return true;
}

// 中继线程的主循环：等 libvncclient 连进来 → 经代理拨真正的目标 → 双向搬字节。
} // namespace

void VncRelay::relayLoop(std::shared_ptr<State> state, ProxyConfig proxy, QString proxyPassword,
                         QString targetHost, quint16 targetPort, int listenFd)
{
    // 1) 等 libvncclient 连上本机中继。它就在隔壁线程里、马上就要连，但用户
    //    也可能在这中间点了"关掉 tab"，所以按 200ms 一轮检查停止标志。
    int clientFd = -1;
    for (int waited = 0; waited < 30000 && !state->stop.load(); waited += 200) {
        pollfd p = {listenFd, POLLIN, 0};
        const int pr = ::poll(&p, 1, 200);
        if (pr <= 0)
            continue;
        clientFd = ::accept(listenFd, nullptr, nullptr);
        break;
    }
    // 只接受这一条连接：连上之后就不该再有别人能连进来（RFB 单连接）。
    ::close(listenFd);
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
        ::close(clientFd);
        return;
    }
    if (state->stop.load()) {
        ::close(dial.fd);
        ::close(clientFd);
        return;
    }

    // 3) 双向搬字节，直到任一方向关闭或收到停止请求。
    char buf[16 * 1024];
    for (;;) {
        if (state->stop.load())
            break;
        pollfd fds[2] = {{clientFd, POLLIN, 0}, {dial.fd, POLLIN, 0}};
        const int pr = ::poll(fds, 2, 200);
        if (pr <= 0)
            continue;
        bool done = false;
        for (int i = 0; i < 2 && !done; ++i) {
            if ((fds[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0)
                continue;
            const int from = i == 0 ? clientFd : dial.fd;
            const int to = i == 0 ? dial.fd : clientFd;
            const ssize_t n = ::recv(from, buf, sizeof(buf), 0);
            if (n <= 0) {
                done = true; // 对端关闭或出错：RFB 是单条连接，一边断了整条就断
                break;
            }
            if (!sendAll(to, buf, static_cast<int>(n))) {
                done = true;
                break;
            }
        }
        if (done)
            break;
    }
    ::close(dial.fd);
    ::close(clientFd);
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

    const int listenFd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listenFd < 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "无法创建本机中继的监听 socket"));
        return 0;
    }
    int one = 1;
    setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    // 只监听回环：中继是给本进程的 libvncclient 用的，不该让局域网里任何人
    // 都能借它当跳板。
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0; // 端口交给内核分配
    if (::bind(listenFd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "无法绑定本机中继的监听地址（%1）")
                              .arg(QString::fromLocal8Bit(strerror(errno))));
        ::close(listenFd);
        return 0;
    }
    if (::listen(listenFd, 1) != 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "本机中继 listen 失败"));
        ::close(listenFd);
        return 0;
    }
    socklen_t len = sizeof(addr);
    if (getsockname(listenFd, reinterpret_cast<sockaddr *>(&addr), &len) != 0) {
        m_state->setError(QCoreApplication::translate("VncRelay", "无法取得本机中继的端口"));
        ::close(listenFd);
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
    // 线程自己负责关掉它手上的 fd（listen/client/代理那两条）；这里只置标志，
    // 不跨线程 close——那会让另一个线程正在用的 fd 突然失效，比等它自己醒
    // （最多 200ms）麻烦得多。
}
#endif // Q_OS_WIN
