#include "terminal/sshsession.h"

namespace
{
// embedPort：ssh 的主目标参数不支持内嵌 `:端口`(端口只能走单独的 -p)，
// 但 -J 的跳板机目标语法支持(也必须)内嵌 `[user@]host[:port]`——两处
// 拼法不一样，用这一个参数区分，不写成两份几乎一样的代码。
QString formatDestination(const QString &username, const QString &host, quint16 port, bool embedPort)
{
    QString dest;
    if (!username.isEmpty())
        dest += username + QStringLiteral("@");
    dest += host;
    if (embedPort && port != 0 && port != 22)
        dest += QStringLiteral(":") + QString::number(port);
    return dest;
}
} // namespace

SshSession::SshSession(const SshConnectParams &params, QWidget *parent) : TerminalSessionBase(parent)
{
    // ssh 进程退出(认证失败、连接被拒……)不自动关 tab——见
    // terminalsessionbase.h 里 setAutoCloseTabOnFinish() 的注释，这正是
    // 实测踩到的那个 bug 的修复。
    setAutoCloseTabOnFinish(false);

    QStringList args;
    if (!params.privateKeyPath.isEmpty())
        args << QStringLiteral("-i") << params.privateKeyPath;
    if (params.port != 0 && params.port != 22)
        args << QStringLiteral("-p") << QString::number(params.port);
    if (params.hasJumpHost) {
        args << QStringLiteral("-J")
             << formatDestination(params.jumpUsername, params.jumpHost, params.jumpPort, true);
    }
    if (!params.loginCommand.isEmpty())
        args << QStringLiteral("-t"); // 见下面的注释：跑完命令还要接一个交互 shell，必须强制分配 pty
    args << formatDestination(params.username, params.host, params.port, false);
    if (!params.loginCommand.isEmpty()) {
        // 之前直接把 loginCommand 当 ssh 的远程命令参数传——这是错的：ssh
        // 一旦带了远程命令，就只跑这一条命令，跑完(或者像 `ls` 这样瞬间
        // 结束)整个会话直接关掉，不会给你一个能继续用的交互 shell，这正是
        // 实测那个"敲完 ls 就再也干不了别的、回车/Ctrl+C 都没反应"的根因
        // ——不是卡住，是 ssh 会话已经结束了，只是没有活的进程能接收你后面
        // 敲的任何按键。改成让远端先跑这条命令，再 exec 一个新的登录 shell
        // 接手，效果才是设计稿例子(`tmux attach || tmux new`)想要的"登录后
        // 执行一下，然后正常继续用这个会话"。
        args << QStringLiteral("%1; exec $SHELL -l").arg(params.loginCommand);
    }

    LaunchParams launch;
    launch.program = QStringLiteral("ssh");
    launch.args = args;
    launch.initialTitle = params.displayName.isEmpty()
                               ? formatDestination(params.username, params.host, params.port, false)
                               : params.displayName;
    configureAndStart(launch);
}
