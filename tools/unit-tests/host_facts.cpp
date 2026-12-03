// 目标系统探测的解析——`/etc/os-release` 那套输出 → HostFacts。
//
// 这里测的是**纯函数**：探测脚本在远端跑（src/ssh/sshworker.cpp 的
// kHostFactsProbeScript），脚本输出就是这里唯一的输入契约。真实服务器上的
// 边界在脚本那头（os-release 缺失、登录 shell 是 fish、exec 被禁），这个测试
// 覆盖的是"拿到输出之后怎么理解"：各种发行版的 ID/家族映射、引号与空值、
// 缺字段时的退化、乱序/多余行不能污染结果。
//
// 跑法：
//   bash tools/build_against_app.sh tools/unit-tests/host_facts.cpp /tmp/host_facts
//   /tmp/host_facts
#include <QCoreApplication>
#include <cstdio>

#include "core/hostfacts.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static QByteArray ubuntuOutput()
{
    return QByteArrayLiteral(
        "TT_OS_ID=ubuntu\n"
        "TT_OS_NAME=Ubuntu\n"
        "TT_OS_PRETTY=Ubuntu 24.04.1 LTS\n"
        "TT_OS_VERSION=24.04\n"
        "TT_OS_CODENAME=noble\n"
        "TT_SYS=Linux\n"
        "TT_KERNEL=6.8.0-45-generic\n"
        "TT_ARCH=x86_64\n"
        "TT_INIT=systemd\n"
        "TT_PKG=apt-get\n"
        "TT_SUDO=1\n");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // 1. 典型 Ubuntu：字段全、家族是 debian。
    {
        const HostFacts facts = hostFactsFromProbe(ubuntuOutput());
        check(facts.isValid(), QStringLiteral("Ubuntu 输出可解析"));
        check(facts.osId == QLatin1String("ubuntu"), QStringLiteral("osId"), facts.osId);
        check(facts.family == QLatin1String("debian"), QStringLiteral("family=debian"), facts.family);
        check(facts.displayName() == QLatin1String("Ubuntu 24.04.1 LTS"), QStringLiteral("展示名取 PRETTY_NAME"),
              facts.displayName());
        check(facts.arch == QLatin1String("x86_64"), QStringLiteral("架构"), facts.arch);
        check(facts.packageManager == QLatin1String("apt-get"), QStringLiteral("包管理器"), facts.packageManager);
        check(facts.hasSudo, QStringLiteral("sudo 标记"));
        check(!facts.isContainer, QStringLiteral("非容器"));
        check(facts.detectedAt > 0, QStringLiteral("探测时间已填"));
    }

    // 2. RHEL 系衍生版：家族归一化，ID 原样保留（图标靠它）。
    {
        HostFacts facts = hostFactsFromProbe(QByteArrayLiteral(
            "TT_OS_ID=rocky\nTT_OS_PRETTY=Rocky Linux 9.4 (Blue Onyx)\nTT_KERNEL=5.14.0\nTT_PKG=dnf\n"));
        check(facts.family == QLatin1String("rhel"), QStringLiteral("rocky → rhel"), facts.family);
        check(facts.osId == QLatin1String("rocky"), QStringLiteral("ID 不被改写"));
        check(facts.hasSudo == false, QStringLiteral("缺字段时布尔值是 false 而不是脏值"));
        check(facts.init.isEmpty(), QStringLiteral("缺 INIT 就是空"));
    }

    // 3. openEuler 的 ID 是大写 E——映射要大小写不敏感（图标回落到通用 Linux，
    //    但家族必须认成 rhel，否则以后部署会选错适配器）。
    {
        const HostFacts facts = hostFactsFromProbe(QByteArrayLiteral(
            "TT_OS_ID=openEuler\nTT_OS_PRETTY=openEuler 24.03 (LTS-SP1)\nTT_PKG=dnf\n"));
        check(facts.family == QLatin1String("rhel"), QStringLiteral("openEuler → rhel（大小写不敏感）"), facts.family);
    }

    // 4. Alpine：apk、没有 VERSION_ID，家族要单独认出来（它不是 debian/rhel）。
    {
        const HostFacts facts = hostFactsFromProbe(QByteArrayLiteral(
            "TT_OS_ID=alpine\nTT_OS_NAME=Alpine Linux\nTT_OS_PRETTY=Alpine Linux v3.20\nTT_PKG=apk\n"));
        check(facts.family == QLatin1String("alpine"), QStringLiteral("alpine → alpine"), facts.family);
        check(facts.displayName() == QLatin1String("Alpine Linux v3.20"), QStringLiteral("Alpine 展示名"));
    }

    // 5. 国产系统：ID 认不出来时家族只能落到 other，但展示名和内核照常。
    {
        const HostFacts facts = hostFactsFromProbe(QByteArrayLiteral(
            "TT_OS_ID=kylin\nTT_OS_NAME=Kylin\nTT_OS_PRETTY=Kylin V10 SP1\nTT_KERNEL=4.19.90\nTT_PKG=yum\n"));
        check(facts.family == QLatin1String("other"), QStringLiteral("未知 ID → other"), facts.family);
        check(facts.displayName() == QLatin1String("Kylin V10 SP1"), QStringLiteral("未知 ID 也保留展示名"));
        check(facts.kernel == QLatin1String("4.19.90"), QStringLiteral("内核"));
    }

    // 6. 没有 os-release 的极简容器/非 Linux：只剩 uname，也要算"有效"——
    //    否则连接列表上连内核都不显示，用户以为探测坏了。
    {
        const HostFacts facts = hostFactsFromProbe(QByteArrayLiteral(
            "TT_SYS=Linux\nTT_KERNEL=5.10.0\nTT_ARCH=aarch64\nTT_INIT=nginx\nTT_CONTAINER=1\n"));
        check(facts.isValid(), QStringLiteral("只有 uname 也算有效"));
        check(facts.displayName() == QLatin1String("Linux"), QStringLiteral("退化到 uname -s"), facts.displayName());
        check(facts.osId.isEmpty(), QStringLiteral("osId 为空"));
        check(facts.isContainer, QStringLiteral("容器标记"));
        check(facts.arch == QLatin1String("aarch64"), QStringLiteral("arm 架构"));
    }

    // 7. 空输出/垃圾输出：不能崩、不能是"有效"。
    {
        check(!hostFactsFromProbe(QByteArray()).isValid(), QStringLiteral("空输出无效"));
        check(!hostFactsFromProbe(QByteArrayLiteral("bash: /bin/sh: No such file or directory\n")).isValid(),
              QStringLiteral("命令失败输出无效"));
    }

    // 8. CRLF 与行尾空白：Windows 上的 sshd/中间层可能改行尾。
    {
        const HostFacts facts = hostFactsFromProbe(
            QByteArrayLiteral("TT_OS_ID=debian\r\nTT_OS_PRETTY=Debian GNU/Linux 12 (bookworm)\r\nTT_KERNEL=6.1.0\r\n"));
        check(facts.osId == QLatin1String("debian"), QStringLiteral("CRLF 要剥掉"), facts.osId);
        check(facts.prettyName == QLatin1String("Debian GNU/Linux 12 (bookworm)"), QStringLiteral("CRLF 不影响值"),
              facts.prettyName);
    }

    // 9. 顺序无关、多余行忽略。
    {
        const HostFacts facts = hostFactsFromProbe(QByteArrayLiteral(
            "TT_KERNEL=6.6.0\n警告：something\nTT_OS_ID=centos\nTT_OS_ID=centos\nTT_ARCH=ppc64le\n"));
        check(facts.osId == QLatin1String("centos"), QStringLiteral("乱序输出仍能解析"));
        check(facts.kernel == QLatin1String("6.6.0"), QStringLiteral("乱序内核"));
        check(facts.arch == QLatin1String("ppc64le"), QStringLiteral("非常见架构原样保留"));
        check(facts.family == QLatin1String("rhel"), QStringLiteral("centos → rhel"));
    }

    // 10. 展示名的三级退化：没有 PRETTY 用 NAME+VERSION，都没有用 sysName。
    {
        const HostFacts facts = hostFactsFromProbe(
            QByteArrayLiteral("TT_OS_ID=fedora\nTT_OS_NAME=Fedora Linux\nTT_OS_VERSION=40\nTT_SYS=Linux\n"));
        check(facts.displayName() == QLatin1String("Fedora Linux 40"), QStringLiteral("NAME + VERSION"), facts.displayName());
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
