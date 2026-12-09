#include "terminal/localterminalsession.h"

#include "core/localshell.h"
#include "ssh/shellintegration.h"
#include "terminal/experimental/termwidget.h"

#include <QDir>
#include <QTimer>

#include <memory>

LocalTerminalSession::LocalTerminalSession(CredentialStore *credentials, QWidget *parent)
    : TerminalSessionBase(credentials, parent)
{
    // 用哪个 shell 由 core/localshell.h 统一决定（Linux 看 $SHELL，Windows 按
    // pwsh > powershell > cmd 的顺序探），连接管理器列表里显示的也是同一个来源，
    // 不在两处各写一份。
    LaunchParams params;
    params.program = localshell::path();
    params.workingDirectory = QDir::homePath();
    params.initialTitle = localshell::displayName();
    configureAndStart(params);

    // 本地 shell 跟 SSH 一样注入 shell 集成：上报工作目录（OSC 7）和每条命令的
    // 退出码（OSC 133），状态栏的「命令失败 · 问 AI」对本地终端也就生效了。
    // 注入内容跟远端完全一致，设置也是同一个开关；默认关。
    //
    // **不能在 start() 一返回就写 pty**：那时 shell 还没起完，内核的 tty 回显
    // 会先把这行打出来，等 bash/readline 启动后又把输入缓冲里的同一行重画一遍
    // ——截图里“脚本显示两次、实际只注入一次”就是这么来的。等第一段输出之后
    // 再等 150ms 没有新输出（说明提示符已经画完、shell 在等输入）再注入，
    // readline 就只会正常回显一次。
#ifdef Q_OS_WIN
    // Windows 的本地 shell 是 PowerShell / pwsh / cmd，注入那行是 bash/zsh 语法
    // （PROMPT_COMMAND / precmd_functions），打进去只会报一屏错。所以 Windows 上
    // 本地终端不注入；SSH 会话照旧（远端通常是 bash/zsh）。
#else
    if (shellintegration::enabled() && terminalWidget() != nullptr) {
        auto *quietTimer = new QTimer(this);
        quietTimer->setSingleShot(true);
        quietTimer->setInterval(150);
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection = connect(terminalWidget(), &TermWidget::incomingData, this,
                              [quietTimer](const QByteArray &) { quietTimer->start(); });
        connect(quietTimer, &QTimer::timeout, this, [this, quietTimer, connection]() {
            QObject::disconnect(*connection);
            quietTimer->stop();
            quietTimer->deleteLater();
            if (terminalWidget() != nullptr)
                terminalWidget()->sendInput(shellintegration::promptCommandLine().toUtf8());
        });
    }
#endif
}
