// ~/.ssh/config 解析（P0-3 SSH 配置导入的底层）。
//
// 覆盖：HostName/User/Port/IdentityFile（含 ~ 展开）/ProxyJump、多别名 Host、
// Host=Value 写法、通配 Host 不生成条目、注释与引号。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/ssh_config.cpp /tmp/ssh_config
//   QT_QPA_PLATFORM=offscreen /tmp/ssh_config
#include <QCoreApplication>
#include <cstdio>

#include "ssh/sshconfigparser.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static const SshConfigHost *find(const QVector<SshConfigHost> &hosts, const QString &alias)
{
    for (const SshConfigHost &host : hosts) {
        if (host.alias == alias)
            return &host;
    }
    return nullptr;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString text = QStringLiteral(
        "# 注释\n"
        "Host web\n"
        "    HostName 10.0.0.1\n"
        "    User deploy\n"
        "    Port 2222\n"
        "    IdentityFile ~/.ssh/id_ed25519\n"
        "    ProxyJump bastion\n"
        "\n"
        "Host db1 db2\n"
        "    HostName=10.0.0.2\n"
        "Host *\n"
        "    User root\n"
        "Host=eq\n"
        "    HostName=\"10.0.0.3\"\n");
    const QVector<SshConfigHost> hosts = sshconfigparser::parse(text, QStringLiteral("/home/me"));

    const SshConfigHost *web = find(hosts, QStringLiteral("web"));
    check(web != nullptr, QStringLiteral("web 条目存在"));
    if (web) {
        check(web->hostName == QStringLiteral("10.0.0.1"), QStringLiteral("HostName"));
        check(web->user == QStringLiteral("deploy"), QStringLiteral("User"));
        check(web->port == 2222, QStringLiteral("Port"));
        check(web->identityFile == QStringLiteral("/home/me/.ssh/id_ed25519"), QStringLiteral("~ 展开"));
        check(web->proxyJump == QStringLiteral("bastion"), QStringLiteral("ProxyJump"));
    }
    check(find(hosts, QStringLiteral("db1")) != nullptr, QStringLiteral("多别名 db1"));
    check(find(hosts, QStringLiteral("db2")) != nullptr, QStringLiteral("多别名 db2"));
    const SshConfigHost *db1 = find(hosts, QStringLiteral("db1"));
    check(db1 && db1->hostName == QStringLiteral("10.0.0.2"), QStringLiteral("HostName= 写法"));
    check(find(hosts, QStringLiteral("*")) == nullptr, QStringLiteral("通配 Host 不生成条目"));
    const SshConfigHost *eq = find(hosts, QStringLiteral("eq"));
    check(eq && eq->hostName == QStringLiteral("10.0.0.3"), QStringLiteral("Host=Value + 引号"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
