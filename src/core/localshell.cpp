#include "core/localshell.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace
{
#ifdef Q_OS_WIN
// Windows 上没有 $SHELL 这个约定，按"用户多半期望哪个"排优先级。
//
// 不用 QStandardPaths::findExecutable 去找 powershell.exe：64 位进程访问
// C:\Windows\System32 是直通的（不存在 WOW64 重定向问题），直接按绝对路径探
// 更省事也更确定；而 pwsh(PowerShell 7) 是独立安装的、位置不固定，那个才需要
// 查 PATH。
QString windowsShell()
{
    // PowerShell 7+：独立安装，装了的人基本都优先用它。
    const QString pwsh = QStandardPaths::findExecutable(QStringLiteral("pwsh"));
    if (!pwsh.isEmpty())
        return QDir::toNativeSeparators(pwsh);

    // Windows PowerShell 5.1：系统自带，位置固定。
    const QString sysDir = QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows")));
    const QString winPs = sysDir + QStringLiteral("/System32/WindowsPowerShell/v1.0/powershell.exe");
    if (QFile::exists(winPs))
        return QDir::toNativeSeparators(winPs);

    // 最后兜底 cmd.exe。COMSPEC 一定是绝对路径，且一定存在。
    const QString comspec = qEnvironmentVariable("COMSPEC");
    if (!comspec.isEmpty() && QFile::exists(comspec))
        return QDir::toNativeSeparators(comspec);

    return QDir::toNativeSeparators(sysDir + QStringLiteral("/System32/cmd.exe"));
}
#endif
} // namespace

QString localshell::path()
{
#ifdef Q_OS_WIN
    return windowsShell();
#else
    return qEnvironmentVariable("SHELL", QStringLiteral("/bin/bash"));
#endif
}

QString localshell::displayName()
{
    // completeBaseName() 而不是 fileName()：Linux 上两者都是 "bash"，Windows 上
    // 前者会去掉 ".exe"，标签页上显示 "powershell" 比 "powershell.exe" 干净。
    return QFileInfo(path()).completeBaseName();
}
