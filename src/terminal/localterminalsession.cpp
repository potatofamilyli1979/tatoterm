#include "terminal/localterminalsession.h"

#include <QDir>
#include <QFileInfo>

LocalTerminalSession::LocalTerminalSession(QWidget *parent) : TerminalSessionBase(parent)
{
    const QString shell = qEnvironmentVariable("SHELL", "/bin/bash");

    LaunchParams params;
    params.program = shell;
    params.workingDirectory = QDir::homePath();
    params.initialTitle = QFileInfo(shell).fileName();
    configureAndStart(params);
}
