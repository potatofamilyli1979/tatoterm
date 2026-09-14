#pragma once

#include <QString>

#include "core/proxyconfig.h"

// 经代理拨一条 TCP 连接（SOCKS5 或 HTTP CONNECT，两种都支持用户名/密码
// 认证）。
//
// **为什么不直接用 QNetworkProxy + QTcpSocket**：调用方是 SshWorker 那种
// "阻塞式工作线程、没有 Qt 事件循环"的地方，而 libssh 要的是一条**裸 fd**
// （SSH_OPTIONS_FD）——QAbstractSocket 不提供"把 fd 交出去"的接口，硬要拿
// 就得 dup() 一份再想办法让 Qt 别把原 fd 一起关掉，绕。裸 socket 上同步做
// 握手，行为完全可预期：每个阶段的超时都是我们自己定的，也不依赖事件循环
// 是否跑起来。将来 SPICE/VNC 接代理（它们要的也是 fd）可以直接复用这里。
//
// POSIX socket 和 WinSock 两个平台都实现了。SOCKS5 / HTTP CONNECT 的握手两边
// 共用一份代码，平台差异只在底层收发、连接、超时、错误码那几个函数里，见
// proxydialer.cpp 里"平台层"那一节。
#ifdef Q_OS_WIN
// Windows 的 socket 句柄是 SOCKET(UINT_PTR，64 位)，存进 int 会截断。qintptr 装得
// 下；INVALID_SOCKET(全 1)按有符号解释正好是 -1，跟 POSIX "-1 表示失败"的约定
// 对得上，ok() 不用分平台。libssh 的 socket_t 在 Windows 上就是 SOCKET。
using ProxySocket = qintptr;
#else
using ProxySocket = int;
#endif

struct ProxyDialResult
{
    ProxySocket fd = -1;
    QString error; // 失败时给人看的中文原因（会原样显示在会话里）
    bool ok() const { return fd >= 0; }
};

// targetHost 是**目标**主机，可以是域名——域名原样交给代理去解析（等价
// curl 的 socks5h / HTTP CONNECT 里写主机名的语义），所以内网名字不需要本机
// 能解析，也不会把查询泄漏给本地 DNS。
//
// password 是代理密码的明文，由调用方从系统密钥链取出来传进来——
// ProxyConfig 里只有 credentialRef，不存密码（见 core/proxyconfig.h）。代理
// 不要求认证时传空。
//
// timeoutMs 同时用于"连上代理"和"代理握手"两个阶段（各自独立计时，不是整条
// 连接共用一个预算）。
//
// 返回的 fd 已经是**阻塞模式、且不带收发超时**（握手期间设的 SO_RCVTIMEO/
// SO_SNDTIMEO 会在返回前清掉，不然会被 libssh 继承，表现为连接时不时报
// EAGAIN）。所有权归调用方：失败时这里已经关掉了，成功时由调用方负责关
// （交给 libssh 的话就是 ssh_free() 关，见 sshworker.cpp）。
ProxyDialResult dialThroughProxy(const ProxyConfig &proxy, const QString &password, const QString &targetHost,
                                 quint16 targetPort, int timeoutMs = 15000);
