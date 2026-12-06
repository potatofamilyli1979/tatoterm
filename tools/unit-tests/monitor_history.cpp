// 监控历史 + 阈值告警状态机（P1-4）。
//
// history：固定窗口、丢最旧、无效样本不进。
// alerts：一个超限事件只报一次；掉回阈值 - 5 才重新武装；5 分钟内不重复通知。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/monitor_history.cpp /tmp/monitor_history
//   QT_QPA_PLATFORM=offscreen /tmp/monitor_history
#include <QCoreApplication>
#include <cstdio>

#include "core/monitoralerts.h"
#include "core/monitorhistory.h"

static int g_failures = 0;
static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static MonitorStats stats(double cpu, quint64 memUsed, quint64 memTotal, quint64 diskUsed, quint64 diskTotal)
{
    MonitorStats s;
    s.valid = true;
    s.cpuPercent = cpu;
    s.memUsedKb = memUsed;
    s.memTotalKb = memTotal;
    s.diskUsedKb = diskUsed;
    s.diskTotalKb = diskTotal;
    s.ratesValid = true;
    s.rxBytesPerSec = 1000;
    s.txBytesPerSec = 500;
    return s;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // ── 历史窗口 ──
    {
        MonitorHistory history(3);
        history.append(stats(10, 1, 2, 1, 2), 1000);
        history.append(MonitorStats{}, 1500); // 无效，不进来
        history.append(stats(20, 1, 2, 1, 2), 2000);
        history.append(stats(30, 1, 2, 1, 2), 3000);
        history.append(stats(40, 1, 2, 1, 2), 4000);
        const QVector<MonitorSample> samples = history.samples();
        check(samples.size() == 3, QStringLiteral("容量 3，只留最近三条"), QString::number(samples.size()));
        if (samples.size() == 3) {
            check(samples.first().cpuPercent == 20 && samples.last().cpuPercent == 40,
                  QStringLiteral("最旧的被丢掉"));
            check(samples.last().timeMs == 4000, QStringLiteral("时间戳保留"));
            check(samples.last().rxBytesPerSec == 1000, QStringLiteral("网速保留"));
        }
        history.clear();
        check(history.isEmpty(), QStringLiteral("clear 清空"));
    }

    // ── 告警：一个事件只报一次、回差、冷却 ──
    {
        MonitorAlertTracker tracker;
        MonitorThresholds thresholds;
        thresholds.cpu = 80;
        thresholds.memory = 80;
        thresholds.disk = 80;

        QVector<MonitorMetric> alerts =
            tracker.update(stats(85, 10, 100, 10, 100), thresholds, 1000);
        check(alerts.size() == 1 && alerts.first() == MonitorMetric::Cpu,
              QStringLiteral("CPU 第一次超限报警"));

        alerts = tracker.update(stats(86, 10, 100, 10, 100), thresholds, 2000);
        check(alerts.isEmpty(), QStringLiteral("持续超限不重复报"));

        // 回差：80-5=75 才算掉下去。76 仍然算"还在超限区"，不重新武装。
        alerts = tracker.update(stats(76, 10, 100, 10, 100), thresholds, 3000);
        check(alerts.isEmpty(), QStringLiteral("回差内不重新武装"));
        alerts = tracker.update(stats(74, 10, 100, 10, 100), thresholds, 4000);
        check(alerts.isEmpty(), QStringLiteral("掉回阈值以下只是武装，不报警"));

        // 冷却 5 分钟：4000ms 时重新超限，距上次报警只有 3 秒，不报。
        alerts = tracker.update(stats(90, 10, 100, 10, 100), thresholds, 4000);
        check(alerts.isEmpty(), QStringLiteral("5 分钟冷却内不重复通知"));

        // 冷却过后再超限才报。
        alerts = tracker.update(stats(90, 10, 100, 10, 100), thresholds, 1000 + 5 * 60 * 1000 + 1);
        check(alerts.size() == 1 && alerts.first() == MonitorMetric::Cpu,
              QStringLiteral("冷却结束后再报"));
    }

    // ── 内存/磁盘/无数据 ──
    {
        MonitorAlertTracker tracker;
        MonitorThresholds thresholds;
        thresholds.cpu = 200; // 实际不会触发（qBound 在设置层做，这里只测数值）
        thresholds.memory = 80;
        thresholds.disk = 90;
        QVector<MonitorMetric> alerts =
            tracker.update(stats(10, 90, 100, 95, 100), thresholds, 1000);
        check(alerts.size() == 2 && alerts.contains(MonitorMetric::Memory)
                  && alerts.contains(MonitorMetric::Disk),
              QStringLiteral("内存和磁盘同时超限各报一次"));
        alerts = tracker.update(stats(10, 0, 0, 0, 0), thresholds, 2000);
        check(alerts.isEmpty(), QStringLiteral("没有内存/磁盘总量时不误报"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
