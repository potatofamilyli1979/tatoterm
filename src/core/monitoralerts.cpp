#include "core/monitoralerts.h"

#include <QCoreApplication>
#include <QSettings>

namespace
{
// 掉到阈值以下至少这么多才重新武装：在阈值线上来回抖不会每 2 秒弹一次。
constexpr int kHysteresisPercent = 5;
// 真抖起来的兜底：同一个指标 5 分钟内最多通知一次。
constexpr qint64 kCooldownMs = 5 * 60 * 1000;
} // namespace

QVector<MonitorMetric> MonitorAlertTracker::update(const MonitorStats &stats, const MonitorThresholds &thresholds,
                                                   qint64 nowMs)
{
    QVector<MonitorMetric> alerts;

    auto step = [&](MonitorMetric metric, State &state, double value, int threshold) {
        // value < 0 表示这一轮没有值（第一次采样算不出 CPU），不参与判断。
        if (value < 0.0)
            return;
        if (!state.armed) {
            if (value < double(threshold - kHysteresisPercent))
                state.armed = true;
            else
                return;
        }
        if (value < double(threshold))
            return;
        if (state.lastAlertMs != 0 && nowMs - state.lastAlertMs < kCooldownMs)
            return;
        state.armed = false;
        state.lastAlertMs = nowMs;
        alerts.append(metric);
    };

    step(MonitorMetric::Cpu, m_cpu, stats.cpuPercent, thresholds.cpu);
    step(MonitorMetric::Memory, m_memory,
         stats.memTotalKb > 0 ? double(stats.memPercent()) : -1.0, thresholds.memory);
    step(MonitorMetric::Disk, m_disk,
         stats.diskTotalKb > 0 ? double(stats.diskPercent()) : -1.0, thresholds.disk);
    return alerts;
}

QString monitorMetricLabel(MonitorMetric metric)
{
    switch (metric) {
    case MonitorMetric::Cpu:
        return QCoreApplication::translate("MonitorAlert", "CPU");
    case MonitorMetric::Memory:
        return QCoreApplication::translate("MonitorAlert", "内存");
    case MonitorMetric::Disk:
        return QCoreApplication::translate("MonitorAlert", "磁盘");
    }
    return {};
}

MonitorThresholds monitorThresholdsFromSettings()
{
    QSettings settings;
    MonitorThresholds thresholds;
    thresholds.cpu = qBound(1, settings.value(QStringLiteral("monitor/cpuThreshold"), 90).toInt(), 100);
    thresholds.memory = qBound(1, settings.value(QStringLiteral("monitor/memoryThreshold"), 90).toInt(), 100);
    thresholds.disk = qBound(1, settings.value(QStringLiteral("monitor/diskThreshold"), 90).toInt(), 100);
    return thresholds;
}

void saveMonitorThresholds(const MonitorThresholds &thresholds)
{
    QSettings settings;
    settings.setValue(QStringLiteral("monitor/cpuThreshold"), qBound(1, thresholds.cpu, 100));
    settings.setValue(QStringLiteral("monitor/memoryThreshold"), qBound(1, thresholds.memory, 100));
    settings.setValue(QStringLiteral("monitor/diskThreshold"), qBound(1, thresholds.disk, 100));
}
