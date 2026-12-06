#pragma once

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include "core/tunnelrules.h"

class SshWorker;
class QTcpServer;
class QTcpSocket;

// SSH 会话里的端口转发（本地 / 远程 / 动态 SOCKS）——GUI 线程这一半。
//
// 跟 SshWorker 的分工：libssh 的通道读写只能在 worker 线程里做，这里负责
// **本地监听和 socket 那一侧**：
//   ● 本地转发：QTcpServer 监听 127.0.0.1:<port>，每来一个连接就向 worker
//     要一条 direct-tcpip 通道，然后把两边字节对接起来；
//   ● 动态代理：同一个本地监听，但先说一遍 SOCKS5（无认证、只支持 CONNECT），
//     解析出目标再开通道；
//   ● 远程转发：请 worker 在远端 listen，对端连进来时 worker 发来一个通道，
//     这里连本机目标再对接。
//
// 规则分两份：**运行态**在这个 manager 里，关 tab 就没了；**配置**存在连接
// 的 protocol_options["tunnels"] 里（core/tunnelrules.h），连上时由
// SshSession 读出来自动启动。会话里临时新增的规则不会写回配置——"临时开
// 一个"和"以后每次都要"是两件明确的事。这个工具仍然不做后台常驻隧道。
class SshTunnelManager : public QObject
{
    Q_OBJECT

public:
    // 用 core/tunnelrules.h 里的枚举：配置里的规则和运行态的规则是同一套
    // 类型，省得两处各定义一份、再写一层转换。
    using Type = TunnelType;

    struct RuleView
    {
        int id = 0;
        Type type = Type::Local;
        QString listenText;  // "127.0.0.1:3307" / "远端 127.0.0.1:9000"
        QString targetText;  // "10.0.3.30:3306" / "SOCKS5" / "本机 127.0.0.1:3000"
        QString state;       // "监听中" / "等待…" / "失败：…"
        int connections = 0;
        quint64 bytesUp = 0;
        quint64 bytesDown = 0;
    };

    explicit SshTunnelManager(SshWorker *worker, QObject *parent = nullptr);
    ~SshTunnelManager() override;

    // 成功返回规则 id（>0），失败返回 0 并写 error。监听地址固定是 127.0.0.1
    // ——跟 `ssh -L` 的默认行为一致，不把本地端口暴露到局域网。
    int addLocal(quint16 listenPort, const QString &targetHost, quint16 targetPort, QString *error);
    int addDynamic(quint16 listenPort, QString *error);
    // bindAddress 空 = 让服务端决定（通常是 127.0.0.1 或 0.0.0.0，取决于
    // sshd 的 GatewayPorts）。
    int addRemote(const QString &bindAddress, quint16 bindPort, const QString &localHost, quint16 localPort,
                  QString *error);
    // 按连接配置里保存的规则启动。返回规则 id，失败返回 0 并写 error。
    int addRule(const TunnelRule &rule, QString *error);

    void remove(int ruleId);
    QVector<RuleView> rules() const;
    // 正在监听的规则数（本地/动态看 server 是否在 listen，远程看服务端是否
    // 确认了监听）。状态栏按钮用它显示"隧道 2"。
    int activeCount() const;

signals:
    void changed();

private:
    struct Rule;
    struct Conn;

    Rule *rule(int ruleId) const;
    Rule *ruleForForward(int forwardId) const;
    bool startServer(Rule *rule, QString *error);

    void onNewConnection(int ruleId);
    void onSocketReadyRead(int ruleId, QTcpSocket *socket);
    void onSocketDisconnected(int ruleId, QTcpSocket *socket);
    void processSocks(Rule *rule, Conn *conn);
    void attachSocket(Rule *rule, QTcpSocket *socket, int tunnelId);
    void dropConn(Rule *rule, Conn *conn, bool closeTunnel);
    void flushPending(Rule *rule, Conn *conn);

    void handleTunnelOpened(int tunnelId);
    void handleTunnelFailed(int tunnelId, const QString &message);
    void handleTunnelData(int tunnelId, const QByteArray &data);
    void handleTunnelClosed(int tunnelId);
    void handleRemoteIncoming(int forwardId, int tunnelId);

    // QPointer：SshSession 销毁时 QObject 子对象按构造顺序删，worker 比这个
    // manager 先建、也就先删，析构里不能再裸调它。
    QPointer<SshWorker> m_worker;
    // QMap：规则按 id（也就是按创建顺序）遍历，界面上的行序才是稳定的。
    QMap<int, Rule *> m_rules;
    QHash<int, Conn *> m_connByTunnel;
    int m_nextRuleId = 1;
    // 析构期间不再发 changed：manager 比 TunnelDialog 先建、也就先销毁，
    // 这时候 emit 会把回调打到还活着的对话框上，让它去访问一个正在拆的
    // manager。
    bool m_shuttingDown = false;
};
