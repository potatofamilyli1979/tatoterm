#pragma once

#include <QString>

#include "terminal/terminalsessionbase.h"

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
};

// SSH 会话——直接 spawn 系统 `ssh` 命令接到 PTY 上，不引入 libssh。理由见
// docs/ARCHITECTURE.md 里专门讨论过的这一条：这条路跟 QTermWidget 的
// Session/Pty 模型天然匹配，ProxyJump(-J)/`~/.ssh/config` 兼容都是白捡的；
// 换成 libssh 意味着要绕开 QTermWidget 现成的"起子进程接 PTY"这条路，自己
// 把 SSH channel 的字节流接到终端渲染层，得不偿失。密码认证默认交给 ssh
// 自己在终端里交互式询问；如果这条 profile 保存过密码(params.password 非
// 空)且系统装了 sshpass，改用 `sshpass -e ssh ...`(密码走环境变量，不出现
// 在 `ps` 参数里)自动喂给这次登录——sshpass 只应答 ssh 自己弹出的密码提示，
// 不影响 agent/密钥认证优先尝试、也不影响首次连接的主机指纹确认提示。
// 没装 sshpass 时静默退回原来的交互式询问，不报错。
class SshSession : public TerminalSessionBase
{
    Q_OBJECT

public:
    explicit SshSession(const SshConnectParams &params, QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Ssh; }
};
