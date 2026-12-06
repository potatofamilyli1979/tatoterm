#include "connectionmanager/tunnelrulesdialog.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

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

QString typeText(TunnelType type)
{
    switch (type) {
    case TunnelType::Local:
        return QCoreApplication::translate("TunnelRulesDialog", "本地");
    case TunnelType::Remote:
        return QCoreApplication::translate("TunnelRulesDialog", "远程");
    case TunnelType::Dynamic:
        return QCoreApplication::translate("TunnelRulesDialog", "SOCKS5");
    }
    return QString();
}

QString listenText(const TunnelRule &rule)
{
    const QString host = rule.type == TunnelType::Remote && !rule.bindAddress.isEmpty()
                             ? rule.bindAddress
                             : QStringLiteral("127.0.0.1");
    return QStringLiteral("%1:%2").arg(host).arg(rule.listenPort);
}

QString targetText(const TunnelRule &rule)
{
    if (rule.type == TunnelType::Dynamic)
        return QStringLiteral("SOCKS5");
    return QStringLiteral("%1:%2").arg(rule.targetHost).arg(rule.targetPort);
}
} // namespace

TunnelRulesDialog::TunnelRulesDialog(const QVector<TunnelRule> &rules, QWidget *parent)
    : FramelessDialog(parent), m_rules(rules)
{
    setWindowTitle(tr("端口转发规则"));
    setFixedSize(680, 520);
    buildUi();
    rebuildTable();
}

void TunnelRulesDialog::buildUi()
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = new QLabel(tr("这些规则保存在连接里，每次连上自动启动。本地监听都绑定 127.0.0.1，"
                               "不会暴露到局域网；临时规则请在会话里的「隧道」弹窗里加。"),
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
    m_type->addItem(tr("本地转发"), int(TunnelType::Local));
    m_type->addItem(tr("动态代理 (SOCKS5)"), int(TunnelType::Dynamic));
    m_type->addItem(tr("远程转发"), int(TunnelType::Remote));

    m_bindLabel = formLabel(tr("远端监听地址"), this);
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
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({tr("类型"), tr("监听"), tr("目标")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 80);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(m_table, 1);

    auto *footer = new QHBoxLayout;
    m_removeButton = new QPushButton(tr("删除选中"), this);
    theme::styleButton(m_removeButton, theme::ButtonVariant::Ghost);
    footer->addWidget(m_removeButton);
    footer->addStretch(1);
    auto *cancel = new QPushButton(tr("取消"), this);
    theme::styleButton(cancel, theme::ButtonVariant::Ghost);
    footer->addWidget(cancel);
    auto *save = new QPushButton(tr("保存"), this);
    theme::styleButton(save, theme::ButtonVariant::Primary);
    footer->addWidget(save);
    layout->addLayout(footer);

    connect(m_type, &QComboBox::currentIndexChanged, this, [this]() { updateFormForType(); });
    connect(m_addButton, &QPushButton::clicked, this, &TunnelRulesDialog::addRule);
    connect(m_removeButton, &QPushButton::clicked, this, &TunnelRulesDialog::removeSelected);
    connect(m_listenPort, &QLineEdit::returnPressed, this, &TunnelRulesDialog::addRule);
    connect(m_targetPort, &QLineEdit::returnPressed, this, &TunnelRulesDialog::addRule);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(save, &QPushButton::clicked, this, &QDialog::accept);

    updateFormForType();
}

void TunnelRulesDialog::updateFormForType()
{
    const auto type = TunnelType(m_type->currentData().toInt());
    const bool remote = type == TunnelType::Remote;
    const bool dynamic = type == TunnelType::Dynamic;

    m_bindLabel->setVisible(remote);
    m_bindAddress->setVisible(remote);
    m_listenLabel->setText(remote ? tr("远端端口") : tr("本地端口"));
    m_targetLabel->setText(remote ? tr("本机目标主机") : tr("目标主机"));
    m_targetHost->setEnabled(!dynamic);
    m_targetPort->setEnabled(!dynamic);
    m_listenPort->setPlaceholderText(remote ? tr("留空由服务端挑选") : QString());
    m_errorLabel->clear();

    if (type == TunnelType::Dynamic && m_listenPort->text() == QLatin1String("8080"))
        m_listenPort->setText(QStringLiteral("1080"));
    if (remote && m_listenPort->text() == QLatin1String("1080"))
        m_listenPort->setText(QStringLiteral("9000"));
}

void TunnelRulesDialog::addRule()
{
    TunnelRule rule;
    rule.type = TunnelType(m_type->currentData().toInt());

    bool listenOk = false;
    const QString listenTextValue = m_listenPort->text().trimmed();
    if (!listenTextValue.isEmpty())
        rule.listenPort = listenTextValue.toUShort(&listenOk);
    if (rule.type != TunnelType::Remote && (!listenOk || rule.listenPort == 0)) {
        m_errorLabel->setText(tr("监听端口要填 1-65535"));
        return;
    }
    if (rule.type == TunnelType::Remote && !listenTextValue.isEmpty() && (!listenOk || rule.listenPort == 0)) {
        m_errorLabel->setText(tr("远端端口要么留空，要么填 1-65535"));
        return;
    }

    if (rule.type != TunnelType::Dynamic) {
        bool targetOk = false;
        rule.targetHost = m_targetHost->text().trimmed();
        rule.targetPort = m_targetPort->text().trimmed().toUShort(&targetOk);
        if (!targetOk || rule.targetPort == 0 || rule.targetHost.isEmpty()) {
            m_errorLabel->setText(tr("目标主机和目标端口都要填"));
            return;
        }
    }
    if (rule.type == TunnelType::Remote)
        rule.bindAddress = m_bindAddress->text().trimmed();

    if (!rule.isValid()) {
        m_errorLabel->setText(tr("规则不完整"));
        return;
    }

    // 同一条连接里两条规则抢同一个监听端口，连上以后第二条必然失败；在
    // 保存阶段就挡掉，别等自动启动时才在终端上冒一句。
    for (const TunnelRule &existing : m_rules) {
        if (existing.type == rule.type && existing.listenPort == rule.listenPort && rule.listenPort != 0
            && existing.bindAddress == rule.bindAddress) {
            m_errorLabel->setText(tr("已经有一条规则在监听 %1 端口 %2")
                                      .arg(typeText(rule.type))
                                      .arg(rule.listenPort));
            return;
        }
    }

    m_errorLabel->clear();
    m_rules.append(rule);
    rebuildTable();
}

void TunnelRulesDialog::removeSelected()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_rules.size())
        return;
    m_rules.removeAt(row);
    rebuildTable();
}

void TunnelRulesDialog::rebuildTable()
{
    m_table->setRowCount(m_rules.size());
    for (int row = 0; row < m_rules.size(); ++row) {
        const TunnelRule &rule = m_rules.at(row);
        m_table->setItem(row, 0, new QTableWidgetItem(typeText(rule.type)));
        m_table->setItem(row, 1, new QTableWidgetItem(listenText(rule)));
        m_table->setItem(row, 2, new QTableWidgetItem(targetText(rule)));
    }
}
