#pragma once

#include <QVector>

#include "core/monitorstats.h"

// 一次采样的历史点。只存要画曲线的字段；-1 表示这一项当时还没有值（比如
// 第一次采样的 CPU），画图时跳过而不是画成 0。
struct MonitorSample
{
    qint64 timeMs = 0;
    double cpuPercent = -1.0;
    int memPercent = 0;
    int diskPercent = 0;
    double rxBytesPerSec = 0.0;
    double txBytesPerSec = 0.0;
};

// 固定窗口的环形历史（默认 300 点 ≈ 10 分钟 @2s）。纯数据结构，不碰界面。
class MonitorHistory
{
public:
    explicit MonitorHistory(int capacity = 300);

    // 无效样本不进来（比如连接刚断、采样块是垃圾）。有效样本按时间追加，
    // 超出容量丢最旧的。
    void append(const MonitorStats &stats, qint64 nowMs);
    void clear();

    QVector<MonitorSample> samples() const { return m_samples; }
    bool isEmpty() const { return m_samples.isEmpty(); }
    int capacity() const { return m_capacity; }

private:
    QVector<MonitorSample> m_samples;
    int m_capacity = 300;
};
