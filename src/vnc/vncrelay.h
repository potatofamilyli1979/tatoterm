#pragma once

#include <QString>
#include <memory>

#include "core/proxyconfig.h"
#include "core/proxydialer.h"

// VNC 的"本机中继"。
//
// **为什么 VNC 要用这种迂回办法**：libvncclient 既没有代理 API，也不接受外部
// 注入 socket——实测把一条已经连好的 fd 塞进 rfbClient::sock，rfbInitClient()
// 照样自己重新 dial（日志里是 ConnectClientToTcpAddr6: connect / Unable to
// connect，注入的 socket 一个字节都没收到）。它唯一肯接受的目标就是
// client->serverHost:serverPort，所以只能在本机开一个监听口、把它指到那里，
// 再由中继经代理连真正的目标、双向搬字节。
//
// 安全性：只 bind 回环地址、端口交给内核随机分配、listen(1) 且**只接受一条
// 连接**（RFB 就是一条 TCP 连接），连上之后立刻关闭监听口。
//
// 已知代价：TLS 场景（VeNCrypt/X509）下 libvncclient 会拿 client->serverHost
// 去核对证书主机名（gnutls_x509_crt_check_hostname，"The certificate's owner
// does not match hostname"就是它报的），而这里 serverHost 只能是 127.0.0.1，
// 所以那种服务器配上代理会因主机名不匹配而失败。不用证书的 VNC（明文或
// AnonTLS，绝大多数部署）不受影响。
//
// POSIX socket 和 WinSock 两个平台都实现了：中继逻辑共用一份，平台差异只在
// vncrelay.cpp 开头"平台层"那几个函数里（跟 core/proxydialer.cpp 同一个做法）。
class VncRelay
{
public:
    VncRelay();
    ~VncRelay();

    // 启动监听并开始等连接（拨号在后台线程里做，这里立刻返回）。
    // 成功返回中继端口；失败返回 0，原因可以从 lastError() 拿到。
    // 必须 proxy.isEnabled() 且 isValid()，否则直接失败。
    quint16 start(const ProxyConfig &proxy, const QString &proxyPassword, const QString &targetHost,
                  quint16 targetPort);

    // 拨号/中继过程中出错时的原因（例如"代理用户名或密码不正确"）。调用方在
    // VNC 连接失败之后读它，好把真实原因显示出来，而不是 libvncclient 那句
    // 笼统的"连接失败"。没出错时是空字符串。
    QString lastError() const;

    // 停止中继：关掉监听口和已建立的两条 socket。线程会在下一次 poll 醒来时
    // 退出（几百毫秒内）；如果它正卡在一次拨号里，会等这次拨号超时才退出
    // ——所以这里**不等线程**，线程自己持有共享状态、不会访问已析构的对象。
    void stop();

private:
    struct State;
    // 中继线程的主循环：等 libvncclient 连进来 → 经代理拨真正的目标 → 双向搬
    // 字节。做成静态成员（而不是 .cpp 里的自由函数）是为了能访问私有的
    // State 类型。
    static void relayLoop(std::shared_ptr<State> state, ProxyConfig proxy, QString proxyPassword,
                          QString targetHost, quint16 targetPort, ProxySocket listenFd);

    std::shared_ptr<State> m_state;
};
