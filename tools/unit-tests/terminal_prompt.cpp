#include <QCoreApplication>
#include <cstdio>

#include "core/terminalprompt.h"

namespace
{
int failures = 0;
void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++failures;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    check(terminalprompt::detect(QStringLiteral("david@host:~$ ")) == terminalprompt::Kind::None,
          QStringLiteral("普通 shell 提示符不误报"));
    check(terminalprompt::detect(QStringLiteral("Reading package lists... Done\n")) == terminalprompt::Kind::None,
          QStringLiteral("普通输出不误报"));
    check(terminalprompt::detect(QStringLiteral("Do you want to continue? [Y/n] ")) == terminalprompt::Kind::Confirmation,
          QStringLiteral("apt [Y/n] 确认"));
    check(terminalprompt::detect(
              QStringLiteral("\x1b[1m*** proxychains4.conf (Y/I/N/O/D/Z) [默认选项=N] ?\x1b[0m"))
              == terminalprompt::Kind::Choice,
          QStringLiteral("dpkg 配置文件选项"));
    check(terminalprompt::detect(QStringLiteral("What would you like to do about it ? Your options are:"))
              == terminalprompt::Kind::Choice,
          QStringLiteral("apt 配置文件提问"));
    check(terminalprompt::detect(QStringLiteral("[sudo] password for david: "))
              == terminalprompt::Kind::Password,
          QStringLiteral("sudo 密码提示"));
    check(terminalprompt::detect(QStringLiteral("Verification code: ")) == terminalprompt::Kind::Password,
          QStringLiteral("TOTP 验证码提示"));
    check(terminalprompt::detect(QStringLiteral("Press any key to continue..."))
              == terminalprompt::Kind::Generic,
          QStringLiteral("等待按键"));
    check(terminalprompt::detect(QStringLiteral("The password was changed.\n$ "))
              == terminalprompt::Kind::None,
          QStringLiteral("历史 password 输出不误报"));
    check(terminalprompt::detect(QStringLiteral("\x1b[2K\x1b[1GDo you want to continue? [Y/n]"))
              == terminalprompt::Kind::Confirmation,
          QStringLiteral("ANSI 控制序列不影响识别"));
    std::printf("\n%s（失败 %d 项）\n", failures == 0 ? "全部通过" : "有失败", failures);
    return failures == 0 ? 0 : 1;
}
