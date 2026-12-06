#include "ssh/tunneldialog.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include "ssh/tunnelmanager.h"
#include "style/theme.h"

namespace
{
QLabel *formLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                 .arg(theme::cssRgba(theme::textAlpha(65))));
    });
    return label;
}

QString formatTraffic(quint64 up, quint64 down)
{
    const QLocale locale;
    return QStringLiteral("↑ %1  ↓ %2")
        .arg(locale.formattedDataSize(qint64(up), 1, QLocale::DataSizeTraditionalFormat),
             locale.formattedDataSize(qint64(down), 1, QLocale::DataSizeTraditionalFormat));
}
} // namespace

TunnelDialog::TunnelDialog(SshTunnelManager *manager, const QString &targetLabel, QWidget *parent)
    : FramelessDialog(parent), m_manager(manager)
{
    setWindowTitle(tr("端口转发 · %1").arg(targetLabel));
    setFixedSize(720, 540);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = new QLabel(tr("这里新增的规则只对当前这条 SSH 连接有效，关掉标签页就失效；"
                               "要每次连上都自动启动，请到连接设置的「端口转发规则」里保存。"
                               "本地监听都绑定在 127.0.0.1，不会暴露到局域网。"),
                            this);
    hint->setWordWrap(true);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    layout->addWidget(hint);

    auto *form = new QGridLayout;
    form->setHorizontalSpacing(theme::kSpace3());
    form->setVerticalSpacing(theme::kSpace2());

    m_type = new QComboBox(this);
    m_type->addItem(tr("本地转发"), int(SshTunnelManager::Type::Local));
    m_type->addItem(tr("动态代理 (SOCKS5)"), int(SshTunnelManager::Type::Dynamic));
    m_type->addItem(tr("远程转发"), int(SshTunnelManager::Type::Remote));

    m_bindLabel = formLabel(tr("监听地址"), this);
    m_bindAddress = new QLineEdit(this);
    m_bindAddress->setPlaceholderText(tr("留空由服务端决定"));

    m_listenLabel = formLabel(tr("本地端口"), this);
    m_listenPort = new QLineEdit(this);
    m_listenPort->setText(QStringLiteral("8080"));

    m_targetLabel = formLabel(tr("目标主机"), this);
    m_targetHost = new QLineEdit(this);
    m_targetHost->setText(QStringLiteral("127.0.0.1"));
    m_targetPort = new QLineEdit(this);
    m_targetPort->setText(QStringLiteral("80"));

    form->addWidget(formLabel(tr("类型"), this), 0, 0);
    form->addWidget(m_bindLabel, 0, 1);
    form->addWidget(m_listenLabel, 0, 2);
    form->addWidget(m_type, 1, 0);
    form->addWidget(m_bindAddress, 1, 1);
    form->addWidget(m_listenPort, 1, 2);
    form->addWidget(m_targetLabel, 2, 0);
    form->addWidget(formLabel(tr("目标端口"), this), 2, 1);
    form->addWidget(m_targetHost, 3, 0);
    form->addWidget(m_targetPort, 3, 1);
    form->setColumnStretch(0, 2);
    form->setColumnStretch(1, 2);
    form->setColumnStretch(2, 1);
    layout->addLayout(form);

    auto *actions = new QHBoxLayout;
    m_errorLabel = new QLabel(this);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(theme::accent700().name()));
    actions->addWidget(m_errorLabel, 1);
    m_addButton = new QPushButton(tr("添加"), this);
    theme::styleButton(m_addButton, theme::ButtonVariant::Primary);
    actions->addWidget(m_addButton);
    layout->addLayout(actions);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(6);
    m_table->setHorizontalHeaderLabels(
        {tr("类型"), tr("监听"), tr("目标"), tr("连接"), tr("流量"), tr("状态")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 84);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_table->setColumnWidth(3, 48);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    m_table->setColumnWidth(4, 170);
    m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(m_table, 1);

    auto *footer = new QHBoxLayout;
    footer->addStretch(1);
    m_removeButton = new QPushButton(tr("删除选中"), this);
    theme::styleButton(m_removeButton, theme::ButtonVariant::Ghost);
    footer->addWidget(m_removeButton);
    layout->addLayout(footer);

    connect(m_type, &QComboBox::currentIndexChanged, this, [this]() { updateFormForType(); });
    connect(m_addButton, &QPushButton::clicked, this, &TunnelDialog::addRule);
    connect(m_removeButton, &QPushButton::clicked, this, &TunnelDialog::removeSelected);
    connect(m_listenPort, &QLineEdit::returnPressed, this, &TunnelDialog::addRule);
    connect(m_targetPort, &QLineEdit::returnPressed, this, &TunnelDialog::addRule);

    // 隧道连接/断开时重建表格；流量每秒在原地刷一次，不重建，免得每秒把
    // 用户的选中行清掉。
    connect(m_manager, &SshTunnelManager::changed, this, [this]() { rebuildTable(); });
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setInterval(1000);
    connect(m_refreshTimer, &QTimer::timeout, this, &TunnelDialog::updateStats);
    m_refreshTimer->start();

    updateFormForType();
    rebuildTable();
}

void TunnelDialog::updateFormForType()
{
    const auto type = SshTunnelManager::Type(m_type->currentData().toInt());
    const bool remote = type == SshTunnelManager::Type::Remote;
    const bool dynamic = type == SshTunnelManager::Type::Dynamic;

    m_bindLabel->setVisible(remote);
    m_bindAddress->setVisible(remote);
    m_listenLabel->setText(remote ? tr("远端端口") : tr("本地端口"));
    m_targetLabel->setText(remote ? tr("本机目标主机") : tr("目标主机"));
    m_targetHost->setEnabled(!dynamic);
    m_targetPort->setEnabled(!dynamic);
    m_errorLabel->clear();

    if (type == SshTunnelManager::Type::Dynamic && m_listenPort->text() == QLatin1String("8080"))
        m_listenPort->setText(QStringLiteral("1080"));
    if (remote && m_listenPort->text() == QLatin1String("1080"))
        m_listenPort->setText(QStringLiteral("9000"));
}

void TunnelDialog::addRule()
{
    bool listenOk = false;
    const quint16 listenPort = m_listenPort->text().trimmed().toUShort(&listenOk);
    if (!listenOk || listenPort == 0) {
        m_errorLabel->setText(tr("监听端口要填 1-65535"));
        return;
    }

    const auto type = SshTunnelManager::Type(m_type->currentData().toInt());
    QString error;
    int id = 0;
    if (type == SshTunnelManager::Type::Dynamic) {
        id = m_manager->addDynamic(listenPort, &error);
    } else {
        bool targetOk = false;
        const quint16 targetPort = m_targetPort->text().trimmed().toUShort(&targetOk);
        const QString targetHost = m_targetHost->text().trimmed();
        if (!targetOk || targetPort == 0 || targetHost.isEmpty()) {
            m_errorLabel->setText(tr("目标主机和目标端口都要填"));
            return;
        }
        if (type == SshTunnelManager::Type::Local) {
            id = m_manager->addLocal(listenPort, targetHost, targetPort, &error);
        } else {
            id = m_manager->addRemote(m_bindAddress->text().trimmed(), listenPort, targetHost, targetPort, &error);
        }
    }

    if (id == 0) {
        m_errorLabel->setText(error.isEmpty() ? tr("添加失败") : error);
        return;
    }
    m_errorLabel->clear();
    rebuildTable();
}

void TunnelDialog::removeSelected()
{
    const int row = m_table->currentRow();
    if (row < 0)
        return;
    QTableWidgetItem *item = m_table->item(row, 0);
    if (item == nullptr)
        return;
    m_manager->remove(item->data(Qt::UserRole).toInt());
    rebuildTable();
}

void TunnelDialog::rebuildTable()
{
    const int selectedRow = m_table->currentRow();
    const int selectedId = (selectedRow >= 0 && m_table->item(selectedRow, 0) != nullptr)
                               ? m_table->item(selectedRow, 0)->data(Qt::UserRole).toInt()
                               : 0;

    const QVector<SshTunnelManager::RuleView> rules = m_manager->rules();
    m_table->setRowCount(rules.size());

    int rowToSelect = -1;
    for (int row = 0; row < rules.size(); ++row) {
        const SshTunnelManager::RuleView &r = rules.at(row);
        QString typeText;
        switch (r.type) {
        case SshTunnelManager::Type::Local:
            typeText = tr("本地");
            break;
        case SshTunnelManager::Type::Dynamic:
            typeText = tr("SOCKS5");
            break;
        case SshTunnelManager::Type::Remote:
            typeText = tr("远程");
            break;
        }

        auto *typeItem = new QTableWidgetItem(typeText);
        typeItem->setData(Qt::UserRole, r.id);
        typeItem->setData(Qt::UserRole + 1, int(r.type));
        m_table->setItem(row, 0, typeItem);
        m_table->setItem(row, 1, new QTableWidgetItem(r.listenText));
        m_table->setItem(row, 2, new QTableWidgetItem(r.targetText));
        auto *connItem = new QTableWidgetItem(QString::number(r.connections));
        connItem->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(row, 3, connItem);
        m_table->setItem(row, 4, new QTableWidgetItem(formatTraffic(r.bytesUp, r.bytesDown)));
        m_table->setItem(row, 5, new QTableWidgetItem(r.state));

        if (r.id == selectedId)
            rowToSelect = row;
    }

    if (rowToSelect >= 0)
        m_table->selectRow(rowToSelect);
    else
        m_table->clearSelection();
}

void TunnelDialog::updateStats()
{
    if (!isVisible())
        return;
    const QVector<SshTunnelManager::RuleView> rules = m_manager->rules();
    if (rules.size() != m_table->rowCount()) {
        rebuildTable();
        return;
    }
    for (int row = 0; row < rules.size(); ++row) {
        const SshTunnelManager::RuleView &r = rules.at(row);
        if (QTableWidgetItem *idItem = m_table->item(row, 0); idItem != nullptr && idItem->data(Qt::UserRole).toInt() != r.id) {
            // 顺序变了（理论上不会，规则表按插入顺序），重建更省事。
            rebuildTable();
            return;
        }
        if (QTableWidgetItem *item = m_table->item(row, 3))
            item->setText(QString::number(r.connections));
        if (QTableWidgetItem *item = m_table->item(row, 4))
            item->setText(formatTraffic(r.bytesUp, r.bytesDown));
        if (QTableWidgetItem *item = m_table->item(row, 5))
            item->setText(r.state);
    }
}
