// SSH agent 密钥列表解析（P2 安全 / FIDO2）。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/ssh_agent.cpp /tmp/ssh_agent
//   QT_QPA_PLATFORM=offscreen /tmp/ssh_agent
#include <QCoreApplication>
#include <cstdio>

#include "ssh/sshagent.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString output = QStringLiteral(
        "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIExample user@laptop\n"
        "sk-ssh-ed25519@openssh.com AAAAGnNrLXNzaC1lZDI1NTE5QG9wZW5zc2guY29tAAAAIExample yubikey\n"
        "sk-ecdsa-sha2-nistp256@openssh.com AAAAInNrLWVjZHNhLXNoYTItbmlzdHAyNTYAAAAIExample fido2\n"
        "\n"
        "# comment\n");
    const QVector<SshAgentKey> keys = sshagent::parseKeyList(output);
    check(keys.size() == 3, QStringLiteral("解析出三把密钥"), QString::number(keys.size()));
    if (keys.size() == 3) {
        check(keys.at(0).type == QStringLiteral("ssh-ed25519") && !keys.at(0).hardware
                  && keys.at(0).comment == QStringLiteral("user@laptop"),
              QStringLiteral("普通 ed25519 不是硬件密钥"));
        check(keys.at(1).hardware
                  && keys.at(1).type == QStringLiteral("sk-ssh-ed25519@openssh.com")
                  && keys.at(1).comment == QStringLiteral("yubikey"),
              QStringLiteral("sk-ssh-ed25519 识别为硬件密钥"));
        check(keys.at(2).hardware
                  && keys.at(2).type == QStringLiteral("sk-ecdsa-sha2-nistp256@openssh.com"),
              QStringLiteral("sk-ecdsa 识别为硬件密钥"));
        check(keys.at(1).publicKey.contains(QStringLiteral("sk-ssh-ed25519@openssh.com")),
              QStringLiteral("保留完整公钥行"));
    }
    check(sshagent::isHardwareKeyType(QStringLiteral("sk-ssh-ed25519@openssh.com")),
          QStringLiteral("isHardwareKeyType sk-ssh"));
    check(sshagent::isHardwareKeyType(QStringLiteral("sk-ecdsa-sha2-nistp256@openssh.com")),
          QStringLiteral("isHardwareKeyType sk-ecdsa"));
    check(!sshagent::isHardwareKeyType(QStringLiteral("ssh-ed25519")),
          QStringLiteral("普通密钥不算硬件"));

    // 没有 agent 时 listKeys 返回空，但不应崩溃；有 agent 也不强断言内容。
    QString error;
    const QVector<SshAgentKey> live = sshagent::listKeys(&error);
    check(error.isEmpty() || !live.isEmpty(), QStringLiteral("listKeys 错误/结果一致"),
          QStringLiteral("keys=%1 error=%2").arg(live.size()).arg(error));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
