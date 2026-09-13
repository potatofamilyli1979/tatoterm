#include "app/auditlogdialog.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "app/settingswidgets.h"
#include "assist/assistapi.h"
#include "assist/assistprotocol.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "style/theme.h"

namespace
{
// 两张表共用同一套 QSS（#FingerprintTable::item 那两条通用规则，跟列数无关），
// 不为第二张另开一份 objectName。
constexpr char kTableObjectName[] = "FingerprintTable";

// 服务端给的是 ISO8601（可能带 Z 或带偏移），解析不出来就返回无效值，界面上
// 显示空——不编造时间。
QDateTime parseIso(const QString &text)
{
    if (text.isEmpty())
        return QDateTime();
    QDateTime parsed = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!parsed.isValid())
        parsed = QDateTime::fromString(text, Qt::ISODate);
    return parsed;
}

QString formatTime(const QString &iso)
{
    const QDateTime parsed = parseIso(iso);
    return parsed.isValid() ? parsed.toLocalTime().toString(QStringLiteral("MM-dd HH:mm")) : QString();
}
} // namespace

AuditLogDialog::AuditLogDialog(TrustStore *trustStore, SyncClient *syncClient, QWidget *parent)
    : FramelessDialog(parent), m_trustStore(trustStore), m_sync(syncClient)
{
    setWindowTitle(tr("审计日志"));
    setFixedSize(780, 460);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    m_categoryBar = settingswidgets::makeSegmented(this, {tr("主机指纹"), tr("远程协助")}, 0,
                                                   [this](int index) { showCategory(index); });
    layout->addWidget(m_categoryBar);

    m_stack = new QStackedWidget(this);
    layout->addWidget(m_stack, 1);

    buildFingerprintTable();
    buildAssistPage();
    showCategory(0);
}

void AuditLogDialog::buildFingerprintTable()
{
    m_fingerprintTable = new QTableWidget(0, 6, this);
    m_fingerprintTable->setObjectName(QString::fromLatin1(kTableObjectName));
    m_fingerprintTable->setHorizontalHeaderLabels(
        {tr("时间"), tr("主机"), tr("协议"), tr("旧指纹"), tr("新指纹"), tr("结果")});
    m_fingerprintTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_fingerprintTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_fingerprintTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_fingerprintTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_fingerprintTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_fingerprintTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
    m_fingerprintTable->setColumnWidth(0, 130);
    m_fingerprintTable->setColumnWidth(1, 150);
    m_fingerprintTable->setColumnWidth(2, 60);
    m_fingerprintTable->setColumnWidth(5, 60);
    m_fingerprintTable->verticalHeader()->setVisible(false);
    m_fingerprintTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_fingerprintTable->setSelectionMode(QAbstractItemView::NoSelection);

    if (m_trustStore != nullptr) {
        const QVector<FingerprintAuditEntry> entries = m_trustStore->listAuditLogEntries();
        m_fingerprintTable->setRowCount(entries.size());
        for (int i = 0; i < entries.size(); ++i) {
            const FingerprintAuditEntry &entry = entries.at(i);
            m_fingerprintTable->setItem(
                i, 0, new QTableWidgetItem(QDateTime::fromSecsSinceEpoch(entry.createdAt).toString(
                                               QStringLiteral("MM-dd HH:mm:ss"))));
            m_fingerprintTable->setItem(
                i, 1, new QTableWidgetItem(QStringLiteral("%1:%2").arg(entry.host).arg(entry.port)));
            m_fingerprintTable->setItem(i, 2, new QTableWidgetItem(entry.protocol.toUpper()));
            m_fingerprintTable->setItem(i, 3, new QTableWidgetItem(entry.oldFingerprint));
            m_fingerprintTable->setItem(i, 4, new QTableWidgetItem(entry.newFingerprint));
            m_fingerprintTable->setItem(i, 5, new QTableWidgetItem(entry.accepted ? tr("接受") : tr("拒绝")));
        }
    }
    m_stack->addWidget(m_fingerprintTable);
}

void AuditLogDialog::buildAssistPage()
{
    auto *page = new QWidget(this);
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(theme::kSpace2());

    m_assistTable = new QTableWidget(0, 6, page);
    m_assistTable->setObjectName(QString::fromLatin1(kTableObjectName));
    m_assistTable->setHorizontalHeaderLabels(
        {tr("时间"), tr("对方"), tr("方向"), tr("共享内容"), tr("权限"), tr("结束")});
    m_assistTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_assistTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_assistTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_assistTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_assistTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    m_assistTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
    m_assistTable->setColumnWidth(0, 120);
    m_assistTable->setColumnWidth(2, 100);
    m_assistTable->setColumnWidth(4, 70);
    m_assistTable->setColumnWidth(5, 110);
    m_assistTable->verticalHeader()->setVisible(false);
    m_assistTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_assistTable->setSelectionMode(QAbstractItemView::NoSelection);
    pageLayout->addWidget(m_assistTable, 1);

    m_assistFilterRow = new QWidget(page);
    auto *filterLayout = new QVBoxLayout(m_assistFilterRow);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(theme::kSpace2());
    m_assistFilter = new QLineEdit(m_assistFilterRow);
    m_assistFilter->setPlaceholderText(tr("筛选：对方 / 共享内容 / 结束原因"));
    connect(m_assistFilter, &QLineEdit::textChanged, this, [this]() { applyAssistFilter(); });
    filterLayout->addWidget(m_assistFilter);
    m_assistStatus = new QLabel(m_assistFilterRow);
    m_assistStatus->setWordWrap(true);
    theme::styleDynamic(m_assistStatus, [this]() {
        m_assistStatus->setStyleSheet(
            QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    filterLayout->addWidget(m_assistStatus);
    pageLayout->addWidget(m_assistFilterRow);

    m_stack->addWidget(page);

    m_assistApi = new AssistApi(m_sync, this);
    loadAssistSessions();
}

void AuditLogDialog::loadAssistSessions()
{
    if (m_sync == nullptr || !m_sync->isLoggedIn()) {
        // 说清楚为什么是空的：记录在服务端，未登录时看不到。这跟"真的没有记录"
        // 是两回事，不能都显示成一张空表。
        m_assistStatus->setText(tr("远程协助记录保存在服务端，登录账号后这里才有内容。"));
        m_assistFilterRow->setVisible(false);
        return;
    }
    m_assistStatus->setText(tr("正在读取…"));
    // since/role 都留空 = 全量、不分方向：服务端一次最多给 200 条，够看。
    m_assistApi->fetchSessions(QString(), QString(),
                               [this](bool ok, const QJsonObject &payload, const QString &error) {
                                   if (!ok) {
                                       m_assistStatus->setText(tr("读取失败：%1").arg(error));
                                       return;
                                   }
                                   const QString me = m_sync->currentEmail();
                                   const QJsonArray sessions = payload.value(QStringLiteral("sessions")).toArray();
                                   m_assistRows.clear();
                                   for (const QJsonValue &value : sessions) {
                                       const QJsonObject session = value.toObject();
                                       const QString ownerEmail =
                                           session.value(QStringLiteral("owner_email")).toString();
                                       const QString helperEmail =
                                           session.value(QStringLiteral("helper_email")).toString();
                                       // "方向"从**我是不是 owner** 判出来，不靠服务端的
                                       // role 参数：这一列是给人看的，要写清"我在哪一边"。
                                       const bool iAmOwner = !me.isEmpty() && ownerEmail == me;
                                       const QString peer = iAmOwner ? helperEmail : ownerEmail;
                                       QStringList labels;
                                       for (const QJsonValue &label :
                                            session.value(QStringLiteral("target_labels")).toArray()) {
                                           const QString text = label.toString().trimmed();
                                           if (!text.isEmpty())
                                               labels << text;
                                       }
                                       const QString scope = session.value(QStringLiteral("granted_scope"))
                                                                 .toString(session.value(QStringLiteral("requested_scope"))
                                                                               .toString());
                                       const QString status = session.value(QStringLiteral("status")).toString();
                                       // 没走到"已接受"的邀请谈不上结束原因，按状态说清结果
                                       // （被拒绝/过期/还没接受），不硬套 end_reason。
                                       const QString startedAt = session.value(QStringLiteral("started_at")).toString();
                                       QString endText;
                                       if (!startedAt.isEmpty()) {
                                           endText = assistproto::endReasonText(
                                               session.value(QStringLiteral("end_reason")).toString());
                                       } else if (status == QLatin1String("declined")) {
                                           endText = assistproto::endReasonText(QStringLiteral("declined"));
                                       } else if (status == QLatin1String("expired")) {
                                           endText = assistproto::endReasonText(QStringLiteral("expired"));
                                       } else {
                                           endText = tr("未接受");
                                       }
                                       const QString when = !startedAt.isEmpty()
                                                                 ? startedAt
                                                                 : session.value(QStringLiteral("requested_at")).toString();
                                       m_assistRows << QStringList{
                                           formatTime(when), peer,
                                           iAmOwner ? tr("我协助他人") : tr("他人协助我"),
                                           labels.isEmpty() ? tr("（未标注）")
                                                            : labels.join(QStringLiteral("、")),
                                           scope == QLatin1String("control") ? tr("可操作") : tr("只读"),
                                           endText};
                                   }
                                   m_assistLoaded = true;
                                   m_assistFilterRow->setVisible(true);
                                   applyAssistFilter();
                               });
}

void AuditLogDialog::applyAssistFilter()
{
    const QString keyword = m_assistFilter != nullptr ? m_assistFilter->text().trimmed() : QString();
    m_assistTable->setRowCount(0);
    int shown = 0;
    for (const QStringList &row : m_assistRows) {
        if (!keyword.isEmpty()) {
            bool hit = false;
            for (const QString &cell : row) {
                if (cell.contains(keyword, Qt::CaseInsensitive)) {
                    hit = true;
                    break;
                }
            }
            if (!hit)
                continue;
        }
        m_assistTable->insertRow(shown);
        for (int column = 0; column < row.size(); ++column)
            m_assistTable->setItem(shown, column, new QTableWidgetItem(row.at(column)));
        ++shown;
    }
    if (!m_assistLoaded)
        return;
    if (m_assistRows.isEmpty()) {
        m_assistStatus->setText(tr("还没有远程协助记录。"));
        return;
    }
    m_assistStatus->setText(keyword.isEmpty()
                                ? tr("共 %1 条记录。").arg(m_assistRows.size())
                                : tr("共 %1 条记录，当前筛选出 %2 条。").arg(m_assistRows.size()).arg(shown));
}

void AuditLogDialog::showCategory(int index)
{
    m_stack->setCurrentIndex(index);
}
