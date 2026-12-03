#include "terminal/localterminalsession.h"

#include "core/localshell.h"
#include "ssh/shellintegration.h"
#include "terminal/experimental/termwidget.h"

#include <QDir>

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
    if (shellintegration::enabled() && terminalWidget() != nullptr)
        terminalWidget()->sendInput(shellintegration::promptCommandLine().toUtf8());
}
