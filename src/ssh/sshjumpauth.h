#pragma once

#include <QString>

struct ssh_session_struct;

// 跳板机(ProxyJump)自己那一跳要用的凭据。**必须单独给**：libssh 为跳板机
// 另开一个 session，那个 session 不继承主 session 的 identity/password；
// 不给的话它只能靠 agent 和 ~/.ssh 里的默认 key，两者都没有时连接直接被
// 重置（实测报 "Socket error: 连接被对方重置"，看起来像网络问题，其实是
// 跳板机认证失败，很容易误判）。见 ssh/sshworker.h 里同名字段的注释。
struct SshJumpCredentials
{
    QString privateKeyPath;
    QString password;
};

// [user@]host[:port]，就是 OpenSSH `-J` / libssh SSH_OPTIONS_PROXYJUMP 认的
// 那套写法（端口 22 不写出来）。正常连接(SshSession)和"测试连接"
// (SshConnectionTester) 拼出来的跳板机目标必须是同一个字符串，所以放在这里
// 共用，而不是两边各抄一份。
QString sshJumpTarget(const QString &username, const QString &host, quint16 port);

// libssh 的跳板机回调实现（C 函数指针只能包一层静态函数转进来，见各处的
// jumpAuthenticate()/jumpVerifyKnownHost()）。返回 0 表示成功/接受，
// -1 表示拒绝。
int sshJumpAuthenticate(ssh_session_struct *session, const SshJumpCredentials &credentials);
// 跳板机的指纹这一轮只做"认识就过、不认识就拒"，**不弹确认框**——弹框需要
// 再走一轮 GUI 握手，而这里是在 libssh 建立跳板连接的内部流程里被调用的，
// 跟主 session 的指纹确认是两个时机，混在一起容易出"两个框叠着弹"。
// 跳板机必须事先在 known_hosts 里（用系统 ssh 连一次就有了），否则明确拒绝
// 而不是默默放行——放行等于对跳板机完全不做身份校验。
int sshJumpVerifyKnownHost(ssh_session_struct *session);
