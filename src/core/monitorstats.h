#pragma once

#include <QString>
#include <QVector>

// 会话内监控（无 agent）的采样解析。

// 一个挂载点的用量。df 给的是 1K 块。
struct MountUsage
{
    QString filesystem;
    QString mountPoint;
    quint64 totalKb = 0;
    quint64 usedKb = 0;

    int percent() const;
};

// Top 进程的一行。cpuPercent / memPercent 是 ps 的 %CPU / %MEM（单核百分比，
// 跟 top 的第一列语义一致）。
struct ProcessUsage
{
    int pid = 0;
    QString name;
    double cpuPercent = 0.0;
    double memPercent = 0.0;
};

// 一次采样算出来的指标。cpuPercent < 0 表示"还没有第二次采样"，算不出差值
// （第一次只能拿到累计值，不能除以零）；内存/磁盘百分比直接由本样本得出；
// 网速是两次采样之间的差值除以真实间隔。
struct MonitorStats
{
    bool valid = false;              // 至少解析到了数据（不是空块）
    double cpuPercent = -1.0;        // 0-100，-1 = 未知
    quint64 memUsedKb = 0;           // 已用 = MemTotal - MemAvailable
    quint64 memTotalKb = 0;
    quint64 diskUsedKb = 0;          // df -P -k / 的已用/总量
    quint64 diskTotalKb = 0;
    // 全部真实挂载点（/、/home、/boot…），根分区也在里面；过滤掉 /dev、
    // /proc、/sys、/run、/snap 这些伪文件系统。
    QVector<MountUsage> mounts;
    QVector<ProcessUsage> topCpu;
    QVector<ProcessUsage> topMem;
    double rxBytesPerSec = 0.0;      // 所有非 lo 网卡的合计
    double txBytesPerSec = 0.0;
    // 网速是不是已经有一个采样间隔作基准了。第一次采样没有基准，这时候
    // 显示 "↑ 0 B/秒" 是假数据，摘要里干脆不出现这一段。
    bool ratesValid = false;

    int memPercent() const;
    int diskPercent() const;

    // 状态栏那一行："CPU 12% · 内存 38% · 磁盘 61% · ↑ 1.2 KB/s ↓ 3.4 KB/s"。
    // 没有的项自动省略（比如第一次采样时 CPU 还显示不了）。
    QString summary() const;
};

// 解析 SshWorker 采样脚本一次吐出的文本块（/proc/stat + meminfo + net/dev +
// df 的原始行），并结合上一次采样算差值。纯函数式、不碰网络，方便单测
// （tools/unit-tests/monitor_stats.cpp）。
class MonitorParser
{
public:
    MonitorStats update(const QString &block, qint64 nowMs);

private:
    bool m_havePrevious = false;
    quint64 m_previousCpuTotal = 0;
    quint64 m_previousCpuIdle = 0;
    quint64 m_previousRx = 0;
    quint64 m_previousTx = 0;
    qint64 m_previousMs = 0;
    MonitorStats m_stats;
};
