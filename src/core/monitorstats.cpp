#include "core/monitorstats.h"

#include <QCoreApplication>
#include <QLocale>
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
} // namespace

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
    stats.valid = haveCpu || haveMem || haveNet || haveDisk;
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
