#include "app/monitorpanel.h"

#include <QAbstractItemView>
#include <QColor>
#include <QCoreApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "style/theme.h"

namespace
{
QString formatKb(quint64 kb)
{
    return QLocale().formattedDataSize(qint64(kb) * 1024, 1, QLocale::DataSizeTraditionalFormat);
}

QString formatRate(double bytesPerSecond)
{
    return QLocale().formattedDataSize(qint64(bytesPerSecond), 1, QLocale::DataSizeTraditionalFormat)
           + QStringLiteral("/s");
}

QLabel *caption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                 .arg(theme::cssRgba(theme::textAlpha(65))));
    });
    return label;
}

void fillTable(QTableWidget *table, int columns)
{
    table->setColumnCount(columns);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(24);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setFocusPolicy(Qt::NoFocus);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
}
} // namespace

// 一张 0-100 的折线图：网格 + 阈值虚线 + 面积填充 + 折线 + 最后一个点。
// 自己画而不是引图表库——三张 100 点的曲线不值得多一个依赖。
class MonitorSparkline : public QWidget
{
public:
    explicit MonitorSparkline(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(52);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setValues(const QVector<double> &values, int threshold)
    {
        m_values = values;
        m_threshold = threshold;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF area = QRectF(rect()).adjusted(2, 3, -2, -3);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme::dividerColor().lighter(190));
        painter.drawRoundedRect(area, 4, 4);

        // 25/50/75 的水平参考线。
        painter.setPen(QPen(theme::dividerColor(), 1));
        for (int percent : {25, 50, 75}) {
            const qreal y = area.bottom() - area.height() * percent / 100.0;
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
        // 阈值线：虚线，红色系，跟实线区分。
        painter.setPen(QPen(QColor(0xc0, 0x76, 0x5c), 1, Qt::DashLine));
        const qreal thresholdY = area.bottom() - area.height() * qBound(1, m_threshold, 100) / 100.0;
        painter.drawLine(QPointF(area.left(), thresholdY), QPointF(area.right(), thresholdY));

        QVector<QPointF> points;
        for (int i = 0; i < m_values.size(); ++i) {
            if (m_values.at(i) < 0.0)
                continue;
            const qreal x = m_values.size() <= 1
                                ? area.right()
                                : area.left() + area.width() * i / qreal(m_values.size() - 1);
            const qreal y = area.bottom() - area.height() * qBound(0.0, m_values.at(i), 100.0) / 100.0;
            points.append(QPointF(x, y));
        }
        if (points.size() < 2) {
            painter.setPen(theme::textAlpha(45));
            painter.drawText(area, Qt::AlignCenter,
                             QCoreApplication::translate("MonitorPanel", "正在采样…"));
            return;
        }

        QPainterPath path;
        path.moveTo(points.first());
        for (int i = 1; i < points.size(); ++i)
            path.lineTo(points.at(i));
        QPainterPath fill = path;
        fill.lineTo(points.last().x(), area.bottom());
        fill.lineTo(points.first().x(), area.bottom());
        fill.closeSubpath();
        QColor fillColor = theme::accent();
        fillColor.setAlpha(38);
        painter.fillPath(fill, fillColor);
        painter.setPen(QPen(theme::accent(), 2));
        painter.drawPath(path);
        painter.setBrush(theme::accent());
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(points.last(), 3, 3);
    }

private:
    QVector<double> m_values;
    int m_threshold = 90;
};

MonitorPanel::MonitorPanel(const QString &targetLabel, QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(tr("会话监控 · %1").arg(targetLabel));
    setFixedSize(760, 720);
    buildUi();
    applyThresholds();
}

void MonitorPanel::buildUi()
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = caption(tr("数据走这条 SSH 连接上的只读采样（/proc + df + ps），"
                            "目标机不需要装任何东西；曲线保留最近约 10 分钟。"),
                         this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_alert = new QLabel(this);
    m_alert->setWordWrap(true);
    m_alert->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(QColor(0xc0, 0x76, 0x5c).name()));
    m_alert->hide();
    layout->addWidget(m_alert);

    // 当前值一行。
    auto *current = new QHBoxLayout;
    current->setSpacing(theme::kSpace4());
    auto makeValue = [this, current](const QString &label) {
        auto *captionLabel = caption(label, this);
        auto *value = new QLabel(this);
        value->setStyleSheet(QStringLiteral("font: 12px 'IBM Plex Mono'; color: %1;")
                                 .arg(theme::cssRgba(theme::textAlpha(85))));
        current->addWidget(captionLabel);
        current->addWidget(value);
        return value;
    };
    m_cpuValue = makeValue(tr("CPU"));
    m_memValue = makeValue(tr("内存"));
    m_diskValue = makeValue(tr("磁盘"));
    m_netValue = makeValue(tr("网络"));
    current->addStretch(1);
    layout->addLayout(current);

    // 三张曲线。
    auto addChart = [this, layout](const QString &label, MonitorSparkline **chart) {
        auto *row = new QHBoxLayout;
        auto *text = caption(label, this);
        text->setFixedWidth(48);
        row->addWidget(text);
        *chart = new MonitorSparkline(this);
        row->addWidget(*chart, 1);
        layout->addLayout(row);
    };
    addChart(tr("CPU"), &m_cpuChart);
    addChart(tr("内存"), &m_memChart);
    addChart(tr("磁盘"), &m_diskChart);

    // 挂载点。
    layout->addWidget(caption(tr("挂载点"), this));
    m_mounts = new QTableWidget(this);
    fillTable(m_mounts, 3);
    m_mounts->setHorizontalHeaderLabels({tr("挂载点"), tr("已用 / 总量"), tr("使用率")});
    m_mounts->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_mounts->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_mounts->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_mounts->setColumnWidth(2, 80);
    // 至少完整露出三行（header + 3*24），多了在表内滚动。
    m_mounts->setMinimumHeight(116);
    m_mounts->setMaximumHeight(154);
    layout->addWidget(m_mounts);

    // Top 进程，左右各一张。
    auto *processTitle = new QHBoxLayout;
    processTitle->addWidget(caption(tr("Top CPU 进程"), this), 1);
    processTitle->addWidget(caption(tr("Top 内存进程"), this), 1);
    layout->addLayout(processTitle);
    auto *processRow = new QHBoxLayout;
    processRow->setSpacing(theme::kSpace3());
    m_topCpu = new QTableWidget(this);
    fillTable(m_topCpu, 3);
    m_topCpu->setHorizontalHeaderLabels({tr("PID"), tr("进程"), QStringLiteral("CPU%")});
    m_topCpu->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_topCpu->setColumnWidth(0, 64);
    m_topCpu->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_topCpu->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_topCpu->setColumnWidth(2, 64);
    m_topCpu->setMaximumHeight(150);
    m_topMem = new QTableWidget(this);
    fillTable(m_topMem, 3);
    m_topMem->setHorizontalHeaderLabels({tr("PID"), tr("进程"), QStringLiteral("MEM%")});
    m_topMem->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_topMem->setColumnWidth(0, 64);
    m_topMem->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_topMem->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_topMem->setColumnWidth(2, 64);
    m_topMem->setMaximumHeight(150);
    processRow->addWidget(m_topCpu, 1);
    processRow->addWidget(m_topMem, 1);
    layout->addLayout(processRow);

    // 阈值。
    auto *thresholdRow = new QHBoxLayout;
    thresholdRow->addWidget(caption(tr("告警阈值"), this));
    auto addThreshold = [this, thresholdRow](const QString &label, QSpinBox **spin) {
        thresholdRow->addWidget(caption(label, this));
        auto *box = new QSpinBox(this);
        box->setRange(1, 100);
        box->setSuffix(QStringLiteral("%"));
        box->setFixedWidth(86);
        *spin = box;
        thresholdRow->addWidget(box);
    };
    addThreshold(tr("CPU"), &m_cpuThreshold);
    addThreshold(tr("内存"), &m_memThreshold);
    addThreshold(tr("磁盘"), &m_diskThreshold);
    thresholdRow->addStretch(1);
    layout->addLayout(thresholdRow);

    const MonitorThresholds savedThresholds = monitorThresholdsFromSettings();
    m_cpuThreshold->setValue(savedThresholds.cpu);
    m_memThreshold->setValue(savedThresholds.memory);
    m_diskThreshold->setValue(savedThresholds.disk);

    connect(m_cpuThreshold, &QSpinBox::valueChanged, this, [this]() { applyThresholds(); });
    connect(m_memThreshold, &QSpinBox::valueChanged, this, [this]() { applyThresholds(); });
    connect(m_diskThreshold, &QSpinBox::valueChanged, this, [this]() { applyThresholds(); });
}

MonitorThresholds MonitorPanel::thresholds() const
{
    MonitorThresholds thresholds;
    thresholds.cpu = m_cpuThreshold->value();
    thresholds.memory = m_memThreshold->value();
    thresholds.disk = m_diskThreshold->value();
    return thresholds;
}

void MonitorPanel::applyThresholds()
{
    const MonitorThresholds values = thresholds();
    saveMonitorThresholds(values);
    m_cpuChart->setValues({}, values.cpu); // 阈值线立即重画，数据下一轮补上
    m_memChart->setValues({}, values.memory);
    m_diskChart->setValues({}, values.disk);
    refreshViews();
}

void MonitorPanel::setData(const MonitorStats &stats, const QVector<MonitorSample> &history)
{
    m_stats = stats;
    m_history = history;
    const MonitorThresholds values = thresholds();
    m_cpuChart->setValues({}, values.cpu);
    m_memChart->setValues({}, values.memory);
    m_diskChart->setValues({}, values.disk);
    refreshViews();
}

void MonitorPanel::refreshViews()
{
    if (!m_stats.valid) {
        m_cpuValue->setText(QStringLiteral("—"));
        m_memValue->setText(QStringLiteral("—"));
        m_diskValue->setText(QStringLiteral("—"));
        m_netValue->setText(QStringLiteral("—"));
        m_alert->hide();
        return;
    }
    const MonitorThresholds values = thresholds();

    const QString cpu = m_stats.cpuPercent >= 0.0 ? QStringLiteral("%1%").arg(qRound(m_stats.cpuPercent))
                                                  : QStringLiteral("—");
    m_cpuValue->setText(cpu);
    const int memPercent = m_stats.memPercent();
    m_memValue->setText(m_stats.memTotalKb > 0
                            ? QStringLiteral("%1%（%2 / %3）")
                                  .arg(memPercent)
                                  .arg(formatKb(m_stats.memUsedKb), formatKb(m_stats.memTotalKb))
                            : QStringLiteral("—"));
    const int diskPercent = m_stats.diskPercent();
    m_diskValue->setText(m_stats.diskTotalKb > 0 ? QStringLiteral("%1%").arg(diskPercent)
                                                 : QStringLiteral("—"));
    m_netValue->setText(m_stats.ratesValid
                            ? QStringLiteral("↑ %1  ↓ %2")
                                  .arg(formatRate(m_stats.rxBytesPerSec), formatRate(m_stats.txBytesPerSec))
                            : QStringLiteral("—"));

    // 超阈值时把当前值标红；告警条列出具体哪几项。
    QStringList alerts;
    auto mark = [&](QLabel *label, bool over) {
        label->setStyleSheet(QStringLiteral("font: 12px 'IBM Plex Mono'; color: %1;")
                                 .arg(over ? QColor(0xc0, 0x76, 0x5c).name()
                                           : theme::cssRgba(theme::textAlpha(85))));
    };
    const bool cpuOver = m_stats.cpuPercent >= 0.0 && m_stats.cpuPercent >= values.cpu;
    const bool memOver = m_stats.memTotalKb > 0 && memPercent >= values.memory;
    const bool diskOver = m_stats.diskTotalKb > 0 && diskPercent >= values.disk;
    mark(m_cpuValue, cpuOver);
    mark(m_memValue, memOver);
    mark(m_diskValue, diskOver);
    if (cpuOver) {
        alerts << tr("CPU %1% ≥ 阈值 %2%").arg(qRound(m_stats.cpuPercent)).arg(values.cpu);
    }
    if (memOver)
        alerts << tr("内存 %1% ≥ 阈值 %2%").arg(memPercent).arg(values.memory);
    if (diskOver)
        alerts << tr("磁盘 %1% ≥ 阈值 %2%").arg(diskPercent).arg(values.disk);
    m_alert->setText(alerts.join(QStringLiteral(" · ")));
    m_alert->setVisible(!alerts.isEmpty());

    // 曲线：CPU 跳过 -1（第一次采样），横轴按历史点数量。
    QVector<double> cpuSeries;
    QVector<double> memSeries;
    QVector<double> diskSeries;
    cpuSeries.reserve(m_history.size());
    memSeries.reserve(m_history.size());
    diskSeries.reserve(m_history.size());
    for (const MonitorSample &sample : m_history) {
        cpuSeries.append(sample.cpuPercent);
        memSeries.append(sample.memPercent);
        diskSeries.append(sample.diskPercent);
    }
    m_cpuChart->setValues(cpuSeries, values.cpu);
    m_memChart->setValues(memSeries, values.memory);
    m_diskChart->setValues(diskSeries, values.disk);

    updateMounts();
    updateProcesses();
}

void MonitorPanel::updateMounts()
{
    const MonitorThresholds values = thresholds();
    m_mounts->setRowCount(m_stats.mounts.size());
    for (int row = 0; row < m_stats.mounts.size(); ++row) {
        const MountUsage &mount = m_stats.mounts.at(row);
        auto *name = new QTableWidgetItem(mount.mountPoint);
        name->setToolTip(mount.filesystem);
        m_mounts->setItem(row, 0, name);
        m_mounts->setItem(row, 1, new QTableWidgetItem(
                                       QStringLiteral("%1 / %2").arg(formatKb(mount.usedKb), formatKb(mount.totalKb))));
        auto *percent = new QTableWidgetItem(QStringLiteral("%1%").arg(mount.percent()));
        if (mount.percent() >= values.disk)
            percent->setForeground(QColor(0xc0, 0x76, 0x5c));
        m_mounts->setItem(row, 2, percent);
    }
}

void MonitorPanel::updateProcesses()
{
    auto fill = [](QTableWidget *table, const QVector<ProcessUsage> &processes, bool mem) {
        table->setRowCount(processes.size());
        for (int row = 0; row < processes.size(); ++row) {
            const ProcessUsage &process = processes.at(row);
            table->setItem(row, 0, new QTableWidgetItem(QString::number(process.pid)));
            table->setItem(row, 1, new QTableWidgetItem(process.name));
            table->setItem(row, 2,
                           new QTableWidgetItem(QStringLiteral("%1%").arg(mem ? process.memPercent : process.cpuPercent,
                                                                         0, 'f', 1)));
        }
    };
    fill(m_topCpu, m_stats.topCpu, false);
    fill(m_topMem, m_stats.topMem, true);
}
