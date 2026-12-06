#include "app/recordingsdialog.h"

#include <QColor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

#include "style/theme.h"

namespace
{
QString formatDuration(qint64 ms)
{
    const qint64 seconds = qMax<qint64>(0, ms / 1000);
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString formatSize(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}
} // namespace

RecordingsDialog::RecordingsDialog(QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(tr("会话录制"));
    resize(940, 580);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    m_hint->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                              .arg(theme::cssRgba(theme::textAlpha(65))));
    layout->addWidget(m_hint);

    m_table = new QTableWidget(0, 7, this);
    m_table->setHorizontalHeaderLabels({tr("开始时间"), tr("会话"), tr("用户"), tr("目标"),
                                        tr("时长"), tr("大小"), tr("状态")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(6, QHeaderView::ResizeToContents);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &RecordingsDialog::updateSelection);
    layout->addWidget(m_table, 1);

    auto *buttons = new QHBoxLayout;
    auto *refresh = new QPushButton(tr("刷新"), this);
    theme::styleButton(refresh, theme::ButtonVariant::Ghost);
    connect(refresh, &QPushButton::clicked, this, &RecordingsDialog::reload);
    buttons->addWidget(refresh);
    m_export = new QPushButton(tr("导出录制…"), this);
    theme::styleButton(m_export, theme::ButtonVariant::Secondary);
    connect(m_export, &QPushButton::clicked, this, &RecordingsDialog::exportSelected);
    buttons->addWidget(m_export);
    m_audit = new QPushButton(tr("导出审计 JSON…"), this);
    theme::styleButton(m_audit, theme::ButtonVariant::Secondary);
    connect(m_audit, &QPushButton::clicked, this, &RecordingsDialog::exportAuditSelected);
    buttons->addWidget(m_audit);
    auto *openDir = new QPushButton(tr("打开目录"), this);
    theme::styleButton(openDir, theme::ButtonVariant::Ghost);
    connect(openDir, &QPushButton::clicked, this, &RecordingsDialog::openDirectory);
    buttons->addWidget(openDir);
    m_delete = new QPushButton(tr("删除"), this);
    theme::styleButton(m_delete, theme::ButtonVariant::Ghost);
    connect(m_delete, &QPushButton::clicked, this, &RecordingsDialog::deleteSelected);
    buttons->addWidget(m_delete);
    buttons->addStretch(1);
    auto *close = new QPushButton(tr("关闭"), this);
    theme::styleButton(close, theme::ButtonVariant::Primary);
    connect(close, &QPushButton::clicked, this, &RecordingsDialog::accept);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    reload();
}

void RecordingsDialog::reload()
{
    QString error;
    m_entries = RecordingStore::list(RecordingStore::defaultDirectory(), &error);
    m_table->setRowCount(m_entries.size());
    for (int row = 0; row < m_entries.size(); ++row) {
        const RecordingEntry &entry = m_entries.at(row);
        const QString time = QDateTime::fromMSecsSinceEpoch(entry.startedAtMs)
                                 .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        m_table->setItem(row, 0, new QTableWidgetItem(time));
        m_table->setItem(row, 1, new QTableWidgetItem(entry.session));
        m_table->setItem(row, 2, new QTableWidgetItem(entry.user));
        m_table->setItem(row, 3, new QTableWidgetItem(entry.host));
        m_table->setItem(row, 4, new QTableWidgetItem(formatDuration(entry.durationMs)));
        m_table->setItem(row, 5, new QTableWidgetItem(formatSize(entry.sizeBytes)));
        m_table->setItem(row, 6, new QTableWidgetItem(entry.finished ? tr("已完成") : tr("未完成/异常退出")));
        if (!entry.finished)
            m_table->item(row, 6)->setForeground(QColor(160, 100, 40));
    }
    if (!error.isEmpty()) {
        m_hint->setText(tr("读取录制目录失败：%1").arg(error));
    } else if (m_entries.isEmpty()) {
        m_hint->setText(tr("还没有录制。打开一个终端，点状态栏的「录制」开始。"
                           "文件目录：%1")
                            .arg(QDir::toNativeSeparators(RecordingStore::defaultDirectory())));
    } else {
        m_hint->setText(tr("共 %1 条录制。录制只保存终端输出，不保存按键；"
                           "密码输入不会回显。目录：%2")
                            .arg(m_entries.size())
                            .arg(QDir::toNativeSeparators(RecordingStore::defaultDirectory())));
    }
    updateSelection();
}

void RecordingsDialog::updateSelection()
{
    const int row = m_table->currentRow();
    const bool valid = row >= 0 && row < m_entries.size();
    m_export->setEnabled(valid);
    m_audit->setEnabled(valid);
    m_delete->setEnabled(valid);
}

void RecordingsDialog::exportSelected()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_entries.size())
        return;
    const QString target = QFileDialog::getExistingDirectory(this, tr("导出到目录"));
    if (target.isEmpty())
        return;
    QString error;
    if (!RecordingStore::exportEntry(m_entries.at(row), target, &error)) {
        QMessageBox::warning(this, tr("导出失败"), error);
        return;
    }
    QMessageBox::information(this, tr("已导出"), tr("录制文件已复制到：%1").arg(QDir::toNativeSeparators(target)));
}

void RecordingsDialog::exportAuditSelected()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_entries.size())
        return;
    const RecordingEntry &entry = m_entries.at(row);
    const QString suggested = QDir(RecordingStore::defaultDirectory())
                                  .filePath(QStringLiteral("audit-%1.json")
                                                .arg(entry.startedAtMs));
    const QString path = QFileDialog::getSaveFileName(this, tr("导出审计 JSON"), suggested,
                                                      tr("JSON 文件 (*.json)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!RecordingStore::exportAuditJson(entry, path, &error)) {
        QMessageBox::warning(this, tr("导出失败"), error);
        return;
    }
    QMessageBox::information(this, tr("已导出"), tr("审计 JSON：%1").arg(QDir::toNativeSeparators(path)));
}

void RecordingsDialog::deleteSelected()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_entries.size())
        return;
    if (QMessageBox::question(this, tr("删除录制"),
                              tr("删除这条录制及其 metadata？此操作不可撤销。"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;
    QString error;
    if (!RecordingStore::remove(m_entries.at(row), &error)) {
        QMessageBox::warning(this, tr("删除失败"), error);
        return;
    }
    reload();
}

void RecordingsDialog::openDirectory()
{
    const QString path = RecordingStore::defaultDirectory();
    QDir().mkpath(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}
