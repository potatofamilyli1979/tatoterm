#include "core/monitorstats.h"

#include <QCoreApplication>
#include <QLocale>
#include <QSet>
#include <QStringList>

namespace
{
QString formatRate(double bytesPerSec)
{
    const QLocale locale;
    return locale.formattedDataSize(qint64(bytesPerSec), 1, QLocale::DataSizeTraditionalFormat)
           + QCoreApplication::translate("MonitorStats", "/秒");
}

int percentOf(quint64 used, quint64 total)
{
    if (total == 0)
        return 0;
    return int((used * 100 + total / 2) / total);
}

// 这些挂载点不是用户关心的"磁盘"。df 本身不告诉我们 fstype（BusyBox 的
// df 也没有 -T），只能按 Filesystem 列 + 挂载点排掉：tmpfs/udev/none 是
// 运行时或内核视图，efivarfs/squashfs 是只读系统镜像；/dev、/proc、/sys
// 整个是内核接口。**不能按 /run/ 前缀一刀切**——/run/media/<user>/<disk>
// 是真实的 U 盘/移动硬盘。
bool isPseudoMount(const MountUsage &mount)
{
    static const QSet<QString> kPseudoFilesystems = {
        QStringLiteral("tmpfs"),   QStringLiteral("devtmpfs"), QStringLiteral("udev"),
        QStringLiteral("none"),    QStringLiteral("efivarfs"), QStringLiteral("squashfs"),
        QStringLiteral("proc"),    QStringLiteral("sysfs"),    QStringLiteral("cgroup"),
        QStringLiteral("cgroup2"), QStringLiteral("devpts"),   QStringLiteral("ramfs"),
    };
    if (kPseudoFilesystems.contains(mount.filesystem))
        return true;
    return mount.mountPoint == QLatin1String("/dev") || mount.mountPoint == QLatin1String("/proc")
           || mount.mountPoint == QLatin1String("/sys") || mount.mountPoint == QLatin1String("/run");
}
} // namespace

int MountUsage::percent() const
{
    return percentOf(usedKb, totalKb);
}

int MonitorStats::memPercent() const
{
    return percentOf(memUsedKb, memTotalKb);
}

int MonitorStats::diskPercent() const
{
    return percentOf(diskUsedKb, diskTotalKb);
}

QString MonitorStats::summary() const
{
    if (!valid)
        return {};

    QStringList parts;
    if (cpuPercent >= 0.0)
        parts << QCoreApplication::translate("MonitorStats", "CPU %1%").arg(qRound(cpuPercent));
    if (memTotalKb > 0)
        parts << QCoreApplication::translate("MonitorStats", "内存 %1%").arg(percentOf(memUsedKb, memTotalKb));
    if (diskTotalKb > 0)
        parts << QCoreApplication::translate("MonitorStats", "磁盘 %1%").arg(percentOf(diskUsedKb, diskTotalKb));
    if (ratesValid) {
        parts << QCoreApplication::translate("MonitorStats", "↑ %1 ↓ %2")
                     .arg(formatRate(rxBytesPerSec), formatRate(txBytesPerSec));
    }
    return parts.join(QStringLiteral(" · "));
}

MonitorStats MonitorParser::update(const QString &block, qint64 nowMs)
{
    quint64 cpuTotal = 0;
    quint64 cpuIdle = 0;
    bool haveCpu = false;

    quint64 memTotal = 0;
    quint64 memAvailable = 0;
    bool haveMem = false;

    quint64 rx = 0;
    quint64 tx = 0;
    bool haveNet = false;

    quint64 diskTotal = 0;
    quint64 diskUsed = 0;
    bool haveDisk = false;
    QVector<MountUsage> mounts;
    QVector<ProcessUsage> topCpu;
    QVector<ProcessUsage> topMem;

    const QStringList lines = block.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty())
            continue;

        // /proc/stat 第一行：cpu user nice system idle iowait irq softirq steal
        if (!haveCpu && line.startsWith(QLatin1String("cpu "))) {
            const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (f.size() >= 8) {
                for (int i = 1; i <= 8; ++i)
                    cpuTotal += f.at(i).toULongLong();
                cpuIdle = f.at(4).toULongLong() + f.at(5).toULongLong();
                haveCpu = true;
            }
            continue;
        }

        // 注意不能用 QString::section()：meminfo 的冒号后面是一串空格，
        // 默认语义会把连续分隔符算成空段，section(1,1) 拿到的是空字符串。
        if (line.startsWith(QLatin1String("MemTotal:"))) {
            const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (f.size() >= 2) {
                memTotal = f.at(1).toULongLong();
                haveMem = true;
            }
            continue;
        }
        if (line.startsWith(QLatin1String("MemAvailable:"))) {
            const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (f.size() >= 2)
                memAvailable = f.at(1).toULongLong();
            continue;
        }

        // df：脚本里每行加了 "DF " 前缀，避免跟 /proc/net/dev 的网卡行混淆。
        // 字段：DF <Filesystem> <1K-blocks> <Used> <Available> <Capacity> <Mount>。
        if (line.startsWith(QLatin1String("DF "))) {
            const QStringList f = line.mid(3).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (f.size() >= 6) {
                MountUsage mount;
                mount.filesystem = f.at(0);
                mount.totalKb = f.at(1).toULongLong();
                mount.usedKb = f.at(2).toULongLong();
                // 挂载点里可能有空格，从第 6 个字段一直拼到最后。
                mount.mountPoint = f.mid(5).join(QLatin1Char(' '));
                bool duplicate = false;
                for (const MountUsage &existing : mounts) {
                    if (existing.mountPoint == mount.mountPoint)
                        duplicate = true;
                }
                if (!duplicate && !isPseudoMount(mount) && mount.totalKb > 0)
                    mounts.append(mount);
            }
            continue;
        }

        // ps：脚本里加了 "PS_CPU " / "PS_MEM " 前缀，字段是
        // pid %cpu %mem comm（comm 里可能有空格，拼回名字）。
        if (line.startsWith(QLatin1String("PS_CPU ")) || line.startsWith(QLatin1String("PS_MEM "))) {
            const bool cpu = line.startsWith(QLatin1String("PS_CPU "));
            const QStringList f = line.mid(7).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (f.size() >= 4) {
                ProcessUsage process;
                process.pid = f.at(0).toInt();
                process.cpuPercent = f.at(1).toDouble();
                process.memPercent = f.at(2).toDouble();
                process.name = f.mid(3).join(QLatin1Char(' '));
                if (process.pid > 0)
                    (cpu ? topCpu : topMem).append(process);
            }
            continue;
        }

        // /proc/net/dev：两行表头之后每行 "  eth0: rx_bytes ... tx_bytes ..."
        // （冒号前是网卡名，冒号后 9 个以上字段，第 1 个是收、第 9 个是发）。
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            const QString name = line.left(colon).trimmed();
            // NFS 之类的 df 行（server:/export）也带冒号，但名字里有 '/'，排除。
            if (!name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char(' '))
                && name != QLatin1String("lo")) {
                const QStringList f =
                    line.mid(colon + 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
                if (f.size() >= 9 && f.at(0).at(0).isDigit()) {
                    rx += f.at(0).toULongLong();
                    tx += f.at(8).toULongLong();
                    haveNet = true;
                    continue;
                }
            }
        }

        // df -P -k / 的最后一行：Filesystem 1024-blocks Used Available Capacity Mounted
        if (line.startsWith(QLatin1Char('/'))) {
            const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (f.size() >= 4 && f.last() == QLatin1String("/")) {
                diskTotal = f.at(1).toULongLong();
                diskUsed = f.at(2).toULongLong();
                haveDisk = true;
            }
        }
    }

    MonitorStats stats;
    for (const MountUsage &mount : mounts) {
        if (mount.mountPoint == QLatin1String("/")) {
            diskTotal = mount.totalKb;
            diskUsed = mount.usedKb;
            haveDisk = true;
        }
    }
    stats.valid = haveCpu || haveMem || haveNet || haveDisk || !mounts.isEmpty() || !topCpu.isEmpty()
                  || !topMem.isEmpty();
    stats.mounts = mounts;
    stats.topCpu = topCpu;
    stats.topMem = topMem;
    if (haveMem) {
        stats.memTotalKb = memTotal;
        stats.memUsedKb = memAvailable <= memTotal ? memTotal - memAvailable : 0;
    }
    if (haveDisk) {
        stats.diskTotalKb = diskTotal;
        stats.diskUsedKb = diskUsed;
    }

    // 差值类指标：CPU 和网速都需要上一次的累计值，第一次采样只能给出绝对量。
    if (m_havePrevious && nowMs > m_previousMs) {
        const double seconds = double(nowMs - m_previousMs) / 1000.0;
        if (haveCpu && cpuTotal > m_previousCpuTotal) {
            const quint64 totalDelta = cpuTotal - m_previousCpuTotal;
            const quint64 idleDelta = cpuIdle >= m_previousCpuIdle ? cpuIdle - m_previousCpuIdle : 0;
            double percent = 100.0 * (1.0 - double(idleDelta) / double(totalDelta));
            stats.cpuPercent = qBound(0.0, percent, 100.0);
        }
        if (haveNet) {
            stats.ratesValid = true;
            // 计数器回绕/重置时 new < prev，这一轮就当 0，不要算出天文数字。
            if (rx >= m_previousRx)
                stats.rxBytesPerSec = double(rx - m_previousRx) / seconds;
            if (tx >= m_previousTx)
                stats.txBytesPerSec = double(tx - m_previousTx) / seconds;
        }
    }

    if (haveCpu) {
        m_previousCpuTotal = cpuTotal;
        m_previousCpuIdle = cpuIdle;
    }
    if (haveNet) {
        m_previousRx = rx;
        m_previousTx = tx;
    }
    m_previousMs = nowMs;
    m_havePrevious = true;
    m_stats = stats;
    return stats;
}
