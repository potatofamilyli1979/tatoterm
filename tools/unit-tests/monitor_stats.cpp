// 会话内监控采样解析（core/monitorstats.cpp）。
//
// 采样脚本在远端跑（src/ssh/sshworker.cpp 的 kMonitorScript），每 ~2 秒吐一个
// 数据块：/proc/stat 第一行 + MemTotal/MemAvailable + /proc/net/dev + df。
// 这个测试用人工构造的块钉住几件事：
//   1. 第一次采样算不出 CPU%（只有累计值），必须给 -1 而不是 0 或垃圾数；
//   2. 第二次用差值算出真实 CPU 占用（idle 涨 750 / total 涨 1000 → 25%）；
//   3. 网速按真实时间差算，lo 不计入；
//   4. 内存用 MemTotal - MemAvailable（不是 MemFree），磁盘用 df 的 Used/Total；
//   5. 计数器回绕（新值比旧值小）时给 0，不能出天文数字；
//   6. 空块/垃圾块 valid=false，不崩。
//
// 跑法：
//   bash tools/build_against_app.sh tools/unit-tests/monitor_stats.cpp /tmp/monitor_stats
//   /tmp/monitor_stats
#include <QCoreApplication>
#include <cstdio>

#include "core/monitorstats.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static QString makeBlock(quint64 cpuUser, quint64 cpuIdle, quint64 memTotal, quint64 memAvail, quint64 rx,
                         quint64 tx, quint64 diskUsed, quint64 diskTotal)
{
    return QStringLiteral(
               "cpu  %1 0 0 %2 0 0 0 0\n"
               "MemTotal:       %3 kB\n"
               "MemAvailable:   %4 kB\n"
               "Inter-|   Receive                                                |  Transmit\n"
               " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets\n"
               "    lo: 999999 1 0 0 0 0 0 0 888888 1 0 0 0 0 0 0\n"
               "  eth0: %5 10 0 0 0 0 0 0 %6 10 0 0 0 0 0 0\n"
               "/dev/sda1 %7 %8 %9 40% /\n"
               "DF /dev/sda1 %7 %8 %9 40% /\n"
               "DF /dev/sdb1 200000 150000 50000 75% /home\n"
               "DF /dev/sda1 1000 500 500 50% /run/media/david/USB\n"
               "DF tmpfs 1000 10 990 1% /run\n"
               "DF efivarfs 118 60 54 53% /sys/firmware/efi/efivars\n"
               "PS_CPU 111 12.5 1.2 nginx\n"
               "PS_CPU 222 3.0 0.5 sshd\n"
               "PS_MEM 333 0.5 20.0 postgres\n")
        .arg(cpuUser)
        .arg(cpuIdle)
        .arg(memTotal)
        .arg(memAvail)
        .arg(rx)
        .arg(tx)
        .arg(diskTotal)
        .arg(diskUsed)
        .arg(diskTotal - diskUsed);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    MonitorParser parser;

    // 第一次采样：累计值都有，但差值类指标还没有基准。
    const MonitorStats first =
        parser.update(makeBlock(150, 850, 1000, 600, 1000, 2000, 40000, 100000), 1000);
    check(first.valid, QStringLiteral("第一次采样有效"));
    check(first.cpuPercent < 0, QStringLiteral("第一次 CPU 未知（-1）"),
          QString::number(first.cpuPercent));
    check(first.memTotalKb == 1000 && first.memUsedKb == 400, QStringLiteral("内存用 Total - Available"),
          QStringLiteral("%1/%2").arg(first.memUsedKb).arg(first.memTotalKb));
    check(first.diskTotalKb == 100000 && first.diskUsedKb == 40000, QStringLiteral("磁盘从 df 取"),
          QStringLiteral("%1/%2").arg(first.diskUsedKb).arg(first.diskTotalKb));
    check(first.mounts.size() == 3, QStringLiteral("多个真实挂载点（tmpfs/efivarfs 被过滤）"),
          QString::number(first.mounts.size()));
    if (first.mounts.size() == 3) {
        check(first.mounts.at(0).mountPoint == QStringLiteral("/")
                  && first.mounts.at(0).percent() == 40,
              QStringLiteral("根分区排第一、百分比正确"));
        check(first.mounts.at(1).mountPoint == QStringLiteral("/home")
                  && first.mounts.at(1).usedKb == 150000 && first.mounts.at(1).percent() == 75,
              QStringLiteral("/home 用量正确"));
        check(first.mounts.at(2).mountPoint == QStringLiteral("/run/media/david/USB"),
              QStringLiteral("/run/media 下的真实磁盘不被误删"));
    }
    check(first.topCpu.size() == 2 && first.topCpu.at(0).pid == 111
              && first.topCpu.at(0).name == QStringLiteral("nginx"),
          QStringLiteral("Top CPU 进程"));
    check(first.topMem.size() == 1 && first.topMem.at(0).name == QStringLiteral("postgres")
              && first.topMem.at(0).memPercent == 20.0,
          QStringLiteral("Top 内存进程"));
    check(first.rxBytesPerSec == 0 && first.txBytesPerSec == 0, QStringLiteral("第一次网速 0（没有基准）"));
    check(!first.ratesValid && !first.summary().contains(QStringLiteral("↑")),
          QStringLiteral("没有基准时摘要里不出现网速"));

    // 1 秒后：CPU total 1000→2000、idle 850→1600（忙 25%），网卡 +2000/+2000。
    const MonitorStats second =
        parser.update(makeBlock(400, 1600, 1000, 600, 3000, 4000, 40000, 100000), 2000);
    check(second.cpuPercent >= 24.5 && second.cpuPercent <= 25.5, QStringLiteral("CPU 差值 = 25%"),
          QString::number(second.cpuPercent));
    check(second.rxBytesPerSec == 2000 && second.txBytesPerSec == 2000, QStringLiteral("网速按 1 秒差值"),
          QStringLiteral("%1/%2").arg(second.rxBytesPerSec).arg(second.txBytesPerSec));

    // lo 的 999999/888888 不能混进来——上面两次的 rx/tx 差值就是 eth0 的。
    check(second.rxBytesPerSec < 10000, QStringLiteral("lo 不计入"));

    const QString summary = second.summary();
    check(summary.contains(QStringLiteral("CPU 25%")), QStringLiteral("摘要包含 CPU"), summary);
    check(summary.contains(QStringLiteral("内存 40%")), QStringLiteral("摘要包含内存百分比"), summary);
    check(summary.contains(QStringLiteral("磁盘 40%")), QStringLiteral("摘要包含磁盘百分比"), summary);

    // 计数器回绕：新值比旧值小 → 0，不能出负数/天文数字。
    const MonitorStats wrapped =
        parser.update(makeBlock(700, 1700, 1000, 600, 10, 20, 40000, 100000), 3000);
    check(wrapped.rxBytesPerSec == 0 && wrapped.txBytesPerSec == 0, QStringLiteral("计数器回绕给 0"),
          QStringLiteral("%1/%2").arg(wrapped.rxBytesPerSec).arg(wrapped.txBytesPerSec));

    // 垃圾块：valid=false，summary 为空，不崩。
    {
        MonitorParser fresh;
        const MonitorStats junk = fresh.update(QStringLiteral("bash: /proc/stat: No such file\n"), 1000);
        check(!junk.valid, QStringLiteral("垃圾块无效"));
        check(junk.summary().isEmpty(), QStringLiteral("无效数据不产出摘要"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
