#pragma once

#include <QPointer>
#include <QString>

#include "core/proxyconfig.h"
#include "core/monitoralerts.h"
#include "core/monitorhistory.h"
#include "core/monitorstats.h"
#include "core/tunnelrules.h"
#include "ssh/sshworker.h"
#include "terminal/terminalsessionbase.h"

class SftpPanel;
class MonitorPanel;
class SshTunnelManager;
class TunnelDialog;

// SshSession 需要的连接参数——由调用方(connectionmanager/connectiondialog
// 保存的 ConnectionProfile)拼好后传进来，跳板机字段是"已解析出的另一条
// profile 的原始字段"，不是格式化好的字符串，ssh 参数的具体拼法(-J 要不要
// 带端口、主目标端口走 -p 不能内嵌等)由 sshsession.cpp 自己处理，调用方
// 不需要知道 ssh 命令行语法的细节。
struct SshConnectParams
{
    QString host;
    quint16 port = 22;
    QString username;
    QString privateKeyPath; // 空 = 不显式指定，让 ssh 自己走 agent/默认 key
    // known_hosts 路径；空 = libssh 默认（~/.ssh/known_hosts）。测试用。
    QString knownHostsPath;
    // 密码认证时从 CredentialStore::loadSync() 取出来的明文密码，空 = 不用
    // 密码自动登录(私钥认证，或者密码认证但没保存过密码)——见 .cpp 里
    // sshpass 那段的注释。只在构造函数这一次性使用，不会被 SshSession 自己
    // 存成员变量长期持有。
    QString password;
    QString loginCommand;   // "登录后执行"，作为远程命令传给 ssh，空 = 不传
    QString displayName;    // tab 标题；空则用 user@host 拼一个

    bool hasJumpHost = false;
    QString jumpHost;
    quint16 jumpPort = 22;
    QString jumpUsername;
    // 跳板机自己的私钥和密码。**必须单独带**——libssh 为跳板机另开一个
    // session，不继承主连接的凭据，见 ssh/sshworker.h 里同名字段的注释。
    QString jumpPrivateKeyPath;
    QString jumpPassword;

    // 代理（SOCKS5 / HTTP CONNECT）。**跟跳板机二选一**，理由见下面 SshSession
    // 的说明和 sshworker.cpp 的 doConnect()。参数由调用方从
    // profile.protocolOptions 里解出来（core/proxyconfig.h）。
    ProxyConfig proxy;
    // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
    QString proxyPassword;
    // 连接配置里保存的端口转发规则（protocol_options["tunnels"]），连上之后
    // 自动启动。空 = 这条连接没有保存规则。
    QVector<TunnelRule> tunnelRules;
};

// SSH 会话——**走 libssh**，不再 spawn 系统 `ssh` 命令。
//
// 换掉的原因见 ssh/sshworker.h 顶部：SFTP 面板需要在同一条已认证连接上开第二
// 个 channel，而复用 spawn 出来的 ssh 连接只能靠 OpenSSH 的 ControlMaster，
// Win32-OpenSSH 不实现它。改用 libssh 之后终端和 SFTP 是一条连接上的两个
// channel、只认证一次、全平台一致，也不再依赖系统装没装 ssh。
//
// 终端不需要本地 pty：TermWidget 跑在外部字节流模式下，libssh 收到的字节直接
// feedIncoming()，用户敲的键从 outgoingData() 出来写回 channel。
//
// 密码认证由 libssh 直接把密码传给协议栈——原来那套借 sshpass 去应答另一个
// 进程终端提示的迂回办法整个不需要了。
class SshSession : public TerminalSessionBase
{
    Q_OBJECT

public:
    explicit SshSession(const SshConnectParams &params, CredentialStore *credentials,
                        QWidget *parent = nullptr);
    ~SshSession() override;

    Protocol protocol() const override { return Protocol::Ssh; }
    // SessionWindow 销毁 tab 之前会调这个，见 core/sessionview.h 的注释。
    void disconnectSession() override;
    QString extraStatus() const override { return m_sftpStatus; }
    QString transferText() const override { return m_transferText; }
    int transferPercent() const override { return m_transferPercent; }
    void cancelTransfer() override;
    bool supportsTunnels() const override { return true; }
    int tunnelCount() const override;
    void showTunnels() override;
    void showMonitor() override;
    bool runAssistantTool(const QString &command, AssistantToolDone done) override;
    QString monitorText() const override { return m_monitorText; }

signals:
    // 主机指纹决策（只有 Changed/Other 值得审计）。SessionWindow 用
    // TrustStore 写本地审计日志；SSH 的 known_hosts 仍然由 worker 维护。
    void hostKeyDecision(SshWorker::HostKeyStatus status, const QString &oldFingerprint,
                         const QString &newFingerprint, bool accepted, const QString &host, quint16 port);
    // 从 SshWorker 转上来的目标系统探测结果——只发一次，连上之后异步到达。
    // 由 SessionWindow 落进 ProfileStore，驱动连接列表的发行版图标和详情
    // 面板的「系统」一节（见 app/sessionwindow.cpp 的 wireSession()）。
    void hostFactsDetected(HostFacts facts);

protected:
    // tab 标题固定是连接名，不跟着远端 shell 的窗口标题变——远端标题是
    // "root@VM-0-17-ubuntu" 这种，开三台机器时三个 tab 长得一模一样，没法
    // 用来认连接。见 terminalsessionbase.h 里 usesShellTitle() 的说明。
    bool usesShellTitle() const override { return false; }
    void appendContextMenuActions(QMenu *menu) override;

private slots:
    void confirmHostKey(SshWorker::HostKeyStatus status, const QString &newFingerprint,
                        const QString &oldFingerprint, const QString &host, quint16 port);
    void promptKeyboardInteractive(const QString &name, const QString &instruction,
                                   const QStringList &prompts, const QVector<int> &echoFlags);

protected:
    QString recordingTarget() const override;

private:
    // 连上之后把配置里的端口转发拉起来。失败不致命——终端上提示一句，
    // 原因记进日志；会话本身继续可用。
    void startSavedTunnels(TermWidget *term);

    SshWorker *m_worker = nullptr;
    SftpPanel *m_sftpPanel = nullptr;
    SshTunnelManager *m_tunnelManager = nullptr;
    // 非模态、关掉就销毁（WA_DeleteOnClose）；QPointer 在它销毁后自动置空。
    QPointer<TunnelDialog> m_tunnelDialog;
    QVector<TunnelRule> m_savedTunnels;
    bool m_savedTunnelsStarted = false;
    MonitorParser m_monitorParser;
    MonitorHistory m_monitorHistory;
    MonitorAlertTracker m_monitorAlerts;
    MonitorStats m_lastMonitorStats;
    QPointer<MonitorPanel> m_monitorPanel;
    // AI 工具调用复用的连接参数；工具走一条新的短连接，不占用终端 channel。
    SshWorker::ConnectParams m_toolParams;
    class BatchRunner *m_toolRunner = nullptr;
    QString m_monitorText;
    QString m_sftpStatus;
    QString m_transferText;
    int m_transferPercent = -1;
};
