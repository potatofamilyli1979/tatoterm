#include "core/monitorhistory.h"

MonitorHistory::MonitorHistory(int capacity) : m_capacity(qMax(2, capacity)) {}

void MonitorHistory::append(const MonitorStats &stats, qint64 nowMs)
{
    if (!stats.valid)
        return;
    MonitorSample sample;
    sample.timeMs = nowMs;
    sample.cpuPercent = stats.cpuPercent;
    sample.memPercent = stats.memPercent();
    sample.diskPercent = stats.diskPercent();
    sample.rxBytesPerSec = stats.ratesValid ? stats.rxBytesPerSec : 0.0;
    sample.txBytesPerSec = stats.ratesValid ? stats.txBytesPerSec : 0.0;
    m_samples.append(sample);
    while (m_samples.size() > m_capacity)
        m_samples.removeFirst();
}

void MonitorHistory::clear()
{
    m_samples.clear();
}
