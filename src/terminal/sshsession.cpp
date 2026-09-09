#include "terminal/sshsession.h"

#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

#include "terminal/terminalsessionbase.h"
#include <qtermwidget.h>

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

// 这条连接的有效 ServerAliveInterval——0 表示"没人设过"，也就是 OpenSSH 的
// 默认值(不发 keepalive)。
//
// 用 `ssh -G` 问 ssh 自己，而不是我们去解析 ~/.ssh/config：这个开关可以来自
// 系统级 ssh_config、用户级 config、Match 块、Host 通配……自己解析一遍等于
// 重新实现 ssh 的配置合并规则，肯定会跟真实行为对不上。`-G` 就是 ssh 提供的
// "把最终生效的配置打印出来"，不会发起任何网络连接，本地几毫秒返回。
//
// 问这一下的目的是**不要覆盖用户自己的设置**：命令行 -o 的优先级最高，无脑
// 加上去会把用户在 ~/.ssh/config 里特意调过的值悄悄顶掉。
int effectiveServerAliveInterval(const QStringList &sshArgs)
{
    QProcess probe;
    probe.start(QStringLiteral("ssh"), QStringList{QStringLiteral("-G")} + sshArgs);
    // 超时/起不来就当"没设过"，走下面加默认值那条路——这只是个优化探测，
    // 失败了不该影响连接本身。
    if (!probe.waitForFinished(2000))
        return 0;
    const QString out = QString::fromUtf8(probe.readAllStandardOutput());
    for (const QString &line : out.split(QLatin1Char('\n'))) {
        // -G 的输出是全小写的 "serveraliveinterval 30" 这种形式。
        if (line.startsWith(QStringLiteral("serveraliveinterval "), Qt::CaseInsensitive))
            return line.section(QLatin1Char(' '), 1, 1).trimmed().toInt();
    }
    return 0;
}
} // namespace

SshSession::SshSession(const SshConnectParams &params, QWidget *parent) : TerminalSessionBase(parent)
{
    // ssh 进程退出(认证失败、连接被拒……)不自动关 tab——见
    // terminalsessionbase.h 里 setAutoCloseTabOnFinish() 的注释，这正是
    // 实测踩到的那个 bug 的修复。
    setAutoCloseTabOnFinish(false);

    QStringList args;
    // 设置页"安全与密钥链 · SSH agent 转发"——这一轮是全局开关，对所有 SSH
    // 连接一视同仁，没有做成单条连接可覆盖(那需要先把 protocolOptions 接成
    // 真的会被读取的字段，这一轮不做，见 Phase 6d 计划里远程桌面页那条同类
    // 限制的说明)。
    if (QSettings().value(QStringLiteral("security/sshAgentForwarding"), false).toBool())
        args << QStringLiteral("-A");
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
    const QString destination = formatDestination(params.username, params.host, params.port, false);

    // 连接保活。不加这个的话，空闲一段时间之后连接会被中间设备(云厂商的公网
    // NAT、安全组、家用路由器的连接跟踪表)当成僵尸悄悄丢掉，而**两端都不会
    // 收到任何通知**：服务端以为还连着，ssh 客户端也以为还连着，界面上一直
    // 显示"已连接"。直到你敲下一个键，ssh 才开始往一条其实已经死了的 TCP 上
    // 写，然后等重传耗尽——默认要十几分钟——才终于报出
    //   Read from remote host x.x.x.x: Connection timed out
    //   client_loop: send disconnect: Broken pipe
    // 这正是实测遇到的现象。
    //
    // ServerAliveInterval 让 ssh 每隔这么多秒发一个加密的存活探测，连接就不会
    // 被判定为空闲而清掉(治本)；真断了的时候也能在 interval × CountMax 秒内
    // 发现并退出，而不是十几分钟(治标，让"已退出"这个状态及时出现在 tab 上)。
    // 30×3 = 最长 90 秒发现，比常见的 NAT 空闲超时(350 秒起)短得多。
    //
    // 只在用户自己没设过的时候才加——见 effectiveServerAliveInterval() 的注释。
    if (effectiveServerAliveInterval(QStringList{destination}) == 0) {
        args << QStringLiteral("-o") << QStringLiteral("ServerAliveInterval=30");
        args << QStringLiteral("-o") << QStringLiteral("ServerAliveCountMax=3");
    }

    args << destination;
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

    // 密码认证且这条 profile 保存过密码——sessionwindow.cpp 已经用
    // CredentialStore::loadSync() 把明文密码取出来传进 params.password 了。
    // 借 sshpass 把它喂给 ssh：密码走 SSHPASS 环境变量(不是 -p 参数，避免
    // 出现在 `ps aux` 的命令行里让同机其它用户看到)，`-e` 告诉 sshpass 从
    // 环境变量读而不是命令行参数读。系统没装 sshpass 就什么都不做，退回
    // 原来"ssh 自己在终端里交互式问密码"的行为，用户体验上只是没有自动
    // 登录，不会报错/连不上。
    if (!params.password.isEmpty()) {
        const QString sshpassPath = QStandardPaths::findExecutable(QStringLiteral("sshpass"));
        if (!sshpassPath.isEmpty()) {
            launch.args.prepend(launch.program);
            launch.args.prepend(QStringLiteral("-e"));
            launch.program = sshpassPath;
            termWidget()->setEnvironment(QStringList{QStringLiteral("SSHPASS=%1").arg(params.password)});
        }
    }

    configureAndStart(launch);
}
