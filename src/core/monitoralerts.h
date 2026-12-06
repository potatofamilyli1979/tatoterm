#pragma once

#include <QString>
#include <QVector>

#include "core/monitorstats.h"

// 监控阈值。三项都是百分比；默认 90。
struct MonitorThresholds
{
    int cpu = 90;
    int memory = 90;
    int disk = 90;
};

enum class MonitorMetric { Cpu, Memory, Disk };

// 阈值告警的状态机：**一个超限事件只报一次**，掉回阈值以下（带 5 个点的
// 回差，避免在阈值线上抖动）才重新武装。另外有 5 分钟冷却——真抖起来也不
// 会每 2 秒弹一次通知。
class MonitorAlertTracker
{
public:
    // 返回这一轮**刚刚**超过阈值、需要通知的指标。
    QVector<MonitorMetric> update(const MonitorStats &stats, const MonitorThresholds &thresholds, qint64 nowMs);

private:
    struct State
    {
        bool armed = true;
        qint64 lastAlertMs = 0;
    };

    State m_cpu;
    State m_memory;
    State m_disk;
};

QString monitorMetricLabel(MonitorMetric metric);

// 阈值存在 QSettings（monitor/cpuThreshold 等），默认 90。监控面板和
// SshSession 的告警判断读的是同一份，不各写一套默认值。
MonitorThresholds monitorThresholdsFromSettings();
void saveMonitorThresholds(const MonitorThresholds &thresholds);
