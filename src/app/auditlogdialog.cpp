#include "app/auditlogdialog.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QHeaderView>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "core/truststore.h"
#include "style/theme.h"

AuditLogDialog::AuditLogDialog(TrustStore *trustStore, QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(QStringLiteral("审计日志"));
    setFixedSize(640, 420);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    m_table = new QTableWidget(0, 6, this);
    // 复用安全页"主机指纹"表已经有的 QSS(#FingerprintTable::item 那两条
    // 通用规则，跟列数无关)，不为这一张表另开一份 objectName。
    m_table->setObjectName(QStringLiteral("FingerprintTable"));
    m_table->setHorizontalHeaderLabels({QStringLiteral("时间"), QStringLiteral("主机"), QStringLiteral("协议"),
                                        QStringLiteral("旧指纹"), QStringLiteral("新指纹"), QStringLiteral("结果")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 130);
    m_table->setColumnWidth(1, 150);
    m_table->setColumnWidth(2, 60);
    m_table->setColumnWidth(5, 60);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(m_table);

    if (trustStore != nullptr) {
        const QVector<FingerprintAuditEntry> entries = trustStore->listAuditLogEntries();
        m_table->setRowCount(entries.size());
        for (int i = 0; i < entries.size(); ++i) {
            const FingerprintAuditEntry &entry = entries.at(i);
            m_table->setItem(
                i, 0, new QTableWidgetItem(QDateTime::fromSecsSinceEpoch(entry.createdAt).toString(
                                               QStringLiteral("MM-dd HH:mm:ss"))));
            m_table->setItem(i, 1, new QTableWidgetItem(QStringLiteral("%1:%2").arg(entry.host).arg(entry.port)));
            m_table->setItem(i, 2, new QTableWidgetItem(entry.protocol.toUpper()));
            m_table->setItem(i, 3, new QTableWidgetItem(entry.oldFingerprint));
            m_table->setItem(i, 4, new QTableWidgetItem(entry.newFingerprint));
            m_table->setItem(i, 5, new QTableWidgetItem(entry.accepted ? QStringLiteral("接受") : QStringLiteral("拒绝")));
        }
    }
}
