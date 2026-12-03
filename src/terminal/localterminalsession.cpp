#include "terminal/localterminalsession.h"

#include "core/localshell.h"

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
}
