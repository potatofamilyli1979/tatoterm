#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "core/monitoralerts.h"
#include "core/monitorhistory.h"
#include "core/monitorstats.h"

class QLabel;
class QSpinBox;
class QTableWidget;
class MonitorSparkline;

// 会话监控面板：从状态栏那行"CPU 12% · 内存 38% · …"点开的窗口。
// 三张曲线（CPU / 内存 / 磁盘，最近 10 分钟）+ 多挂载点 + Top 进程 +
// 阈值设置。数据由 SshSession 每 ~2 秒推一次，面板自己不采样。
class MonitorPanel : public FramelessDialog
{
    Q_OBJECT

public:
    explicit MonitorPanel(const QString &targetLabel, QWidget *parent = nullptr);

    // stats 是这一轮的值；history 是最近 10 分钟的采样（含这一轮）。
    void setData(const MonitorStats &stats, const QVector<MonitorSample> &history);

    MonitorThresholds thresholds() const;

private:
    void buildUi();
    void applyThresholds();
    void refreshViews();
    void updateMounts();
    void updateProcesses();

    QLabel *m_cpuValue = nullptr;
    QLabel *m_memValue = nullptr;
    QLabel *m_diskValue = nullptr;
    QLabel *m_netValue = nullptr;
    QLabel *m_alert = nullptr;
    MonitorSparkline *m_cpuChart = nullptr;
    MonitorSparkline *m_memChart = nullptr;
    MonitorSparkline *m_diskChart = nullptr;
    QTableWidget *m_mounts = nullptr;
    QTableWidget *m_topCpu = nullptr;
    QTableWidget *m_topMem = nullptr;
    QSpinBox *m_cpuThreshold = nullptr;
    QSpinBox *m_memThreshold = nullptr;
    QSpinBox *m_diskThreshold = nullptr;

    MonitorStats m_stats;
    QVector<MonitorSample> m_history;
};
