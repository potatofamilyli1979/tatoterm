#include "connectionmanager/sshconfigimportdialog.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "style/theme.h"

SshConfigImportDialog::SshConfigImportDialog(const QVector<SshConfigHost> &hosts,
                                             const QString &configPath, QWidget *parent)
    : FramelessDialog(parent), m_hosts(hosts)
{
    setWindowTitle(tr("导入 SSH 配置"));
    resize(760, 520);

    auto *body = new QWidget(this);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace2());

    auto *info = new QLabel(body);
    info->setWordWrap(true);
    if (hosts.isEmpty()) {
        info->setText(tr("没有可导入的 Host：%1 不存在、为空，或里面只有通配 Host。").arg(configPath));
    } else {
        info->setText(tr("从 %1 读取到 %2 条 Host。勾选要导入的连接；known_hosts 由 libssh 直接使用，无需导入。")
                           .arg(configPath)
                           .arg(hosts.size()));
    }
    layout->addWidget(info);

    m_table = new QTableWidget(hosts.size(), 6, body);
    m_table->setHorizontalHeaderLabels({tr("选"), tr("别名"), tr("主机"), tr("端口"), tr("用户"), tr("跳板机")});
    // 「选」就是勾选框那一列；不要让它按默认宽度拉出一大块空白，按内容收缩。
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    for (int row = 0; row < m_hosts.size(); ++row) {
        const SshConfigHost &host = m_hosts.at(row);
        auto *check = new QTableWidgetItem();
        check->setFlags(check->flags() | Qt::ItemIsUserCheckable);
        check->setCheckState(Qt::Checked);
        check->setTextAlignment(Qt::AlignCenter);
        check->setToolTip(tr("勾选后导入这条 Host"));
        m_table->setItem(row, 0, check);
        const QStringList cells = {host.alias, host.hostName,
                                   host.port > 0 ? QString::number(host.port) : tr("默认"),
                                   host.user, host.proxyJump};
        for (int col = 1; col < 6; ++col) {
            auto *item = new QTableWidgetItem(cells.value(col - 1));
            item->setToolTip(cells.value(col - 1));
            m_table->setItem(row, col, item);
        }
    }
    layout->addWidget(m_table, 1);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->addStretch(1);
    auto *cancel = new QPushButton(tr("取消"), body);
    theme::styleButton(cancel, theme::ButtonVariant::Secondary);
    connect(cancel, &QPushButton::clicked, this, &SshConfigImportDialog::reject);
    buttonRow->addWidget(cancel);
    auto *import = new QPushButton(tr("导入"), body);
    theme::styleButton(import, theme::ButtonVariant::Primary);
    import->setEnabled(!hosts.isEmpty());
    connect(import, &QPushButton::clicked, this, &SshConfigImportDialog::accept);
    buttonRow->addWidget(import);
    layout->addLayout(buttonRow);

    bodyLayout()->addWidget(body);
}

QVector<SshConfigHost> SshConfigImportDialog::selectedHosts() const
{
    QVector<SshConfigHost> selected;
    if (m_table == nullptr)
        return selected;
    for (int row = 0; row < m_hosts.size() && row < m_table->rowCount(); ++row) {
        const QTableWidgetItem *check = m_table->item(row, 0);
        if (check != nullptr && check->checkState() == Qt::Checked)
            selected.append(m_hosts.at(row));
    }
    return selected;
}
