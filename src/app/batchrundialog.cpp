#include "app/batchrundialog.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "app/batchrunner.h"
#include "app/sshparams.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "style/theme.h"

namespace
{
constexpr int kProfileIdRole = Qt::UserRole + 1;
constexpr int kResultIndexRole = Qt::UserRole + 1;

QLabel *caption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                 .arg(theme::cssRgba(theme::textAlpha(65))));
    });
    return label;
}

QString stateText(BatchResult::State state)
{
    switch (state) {
    case BatchResult::State::Pending:
        return QCoreApplication::translate("BatchRunDialog", "排队中");
    case BatchResult::State::Running:
        return QCoreApplication::translate("BatchRunDialog", "运行中");
    case BatchResult::State::Success:
        return QCoreApplication::translate("BatchRunDialog", "成功");
    case BatchResult::State::Failed:
        return QCoreApplication::translate("BatchRunDialog", "失败");
    case BatchResult::State::Timeout:
        return QCoreApplication::translate("BatchRunDialog", "超时");
    case BatchResult::State::Cancelled:
        return QCoreApplication::translate("BatchRunDialog", "已取消");
    }
    return {};
}

QString endpointFor(const ConnectionProfile &profile)
{
    QString text = profile.username.isEmpty() ? profile.host
                                              : QStringLiteral("%1@%2").arg(profile.username, profile.host);
    if (profile.port != 0)
        text += QStringLiteral(":%1").arg(profile.port);
    return text;
}
} // namespace

BatchRunDialog::BatchRunDialog(ProfileStore *store, CredentialStore *credentials, QWidget *parent)
    : FramelessDialog(parent), m_store(store), m_credentials(credentials)
{
    setWindowTitle(tr("批量执行"));
    setFixedSize(920, 760);
    m_runner = new BatchRunner(this);
    buildUi();
    reloadHosts();

    connect(m_runner, &BatchRunner::started, this, [this]() {
        m_progress->setText(tr("执行中…"));
    });
    connect(m_runner, &BatchRunner::resultUpdated, this, &BatchRunDialog::updateResultRow);
    connect(m_runner, &BatchRunner::progress, this, [this](int done, int total) {
        m_progress->setText(tr("已完成 %1 / %2").arg(done).arg(total));
    });
    connect(m_runner, &BatchRunner::finished, this, [this]() {
        // 不要 setEnabled(false) 整个 config：取消按钮也在里面，一起灰掉就
        // 没法中途取消了。只锁输入。
        m_hosts->setEnabled(true);
        m_filter->setEnabled(true);
        m_command->setEnabled(true);
        m_concurrency->setEnabled(true);
        m_timeout->setEnabled(true);
        m_start->setText(tr("再次执行"));
        m_start->setEnabled(true);
        m_cancel->setEnabled(false);
    });
}

void BatchRunDialog::buildUi()
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = caption(tr("选主机、写同一条命令，按并发数一起跑。每台的退出码和输出会收在下面，"
                            "主机指纹未确认的会直接失败（先用普通连接确认一次）。"),
                         this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    auto *config = new QWidget(splitter);
    auto *configLayout = new QHBoxLayout(config);
    configLayout->setContentsMargins(0, 0, 0, 0);
    configLayout->setSpacing(theme::kSpace3());

    // 左：主机多选。
    auto *hostPanel = new QWidget(config);
    auto *hostLayout = new QVBoxLayout(hostPanel);
    hostLayout->setContentsMargins(0, 0, 0, 0);
    hostLayout->setSpacing(theme::kSpace2());
    hostLayout->addWidget(caption(tr("目标主机（仅 SSH）"), hostPanel));
    m_filter = new QLineEdit(hostPanel);
    m_filter->setPlaceholderText(tr("过滤主机…"));
    m_filter->setClearButtonEnabled(true);
    connect(m_filter, &QLineEdit::textChanged, this, [this]() {
        for (int i = 0; i < m_hosts->count(); ++i) {
            QListWidgetItem *item = m_hosts->item(i);
            item->setHidden(!m_filter->text().trimmed().isEmpty()
                            && !item->text().contains(m_filter->text(), Qt::CaseInsensitive));
        }
    });
    hostLayout->addWidget(m_filter);
    m_hosts = new QListWidget(hostPanel);
    m_hosts->setSelectionMode(QAbstractItemView::NoSelection);
    hostLayout->addWidget(m_hosts, 1);
    auto *selectRow = new QHBoxLayout;
    auto *all = new QPushButton(tr("全选"), hostPanel);
    theme::styleButton(all, theme::ButtonVariant::Ghost);
    auto *none = new QPushButton(tr("全不选"), hostPanel);
    theme::styleButton(none, theme::ButtonVariant::Ghost);
    connect(all, &QPushButton::clicked, this, [this]() { setAllChecked(true); });
    connect(none, &QPushButton::clicked, this, [this]() { setAllChecked(false); });
    selectRow->addWidget(all);
    selectRow->addWidget(none);
    selectRow->addStretch(1);
    hostLayout->addLayout(selectRow);
    configLayout->addWidget(hostPanel, 2);

    // 右：命令、并发、超时。
    auto *formPanel = new QWidget(config);
    auto *formLayout = new QVBoxLayout(formPanel);
    formLayout->setContentsMargins(0, 0, 0, 0);
    formLayout->setSpacing(theme::kSpace2());
    formLayout->addWidget(caption(tr("命令（在每台机器上通过登录 shell 执行）"), formPanel));
    m_command = new QPlainTextEdit(formPanel);
    m_command->setFont(theme::monoFont(10));
    m_command->setPlaceholderText(QStringLiteral("uptime\n# 多行也行，整段交给远端 shell"));
    formLayout->addWidget(m_command, 1);

    auto *numbers = new QHBoxLayout;
    numbers->addWidget(caption(tr("并发"), formPanel));
    m_concurrency = new QSpinBox(formPanel);
    m_concurrency->setRange(1, 8);
    m_concurrency->setValue(QSettings().value(QStringLiteral("batch/concurrency"), 4).toInt());
    numbers->addWidget(m_concurrency);
    numbers->addSpacing(theme::kSpace4());
    numbers->addWidget(caption(tr("单台超时"), formPanel));
    m_timeout = new QSpinBox(formPanel);
    m_timeout->setRange(1, 600);
    m_timeout->setSuffix(tr(" 秒"));
    m_timeout->setValue(QSettings().value(QStringLiteral("batch/timeoutSeconds"), 60).toInt());
    numbers->addWidget(m_timeout);
    numbers->addStretch(1);
    m_start = new QPushButton(tr("开始执行"), formPanel);
    theme::styleButton(m_start, theme::ButtonVariant::Primary);
    numbers->addWidget(m_start);
    m_cancel = new QPushButton(tr("取消"), formPanel);
    theme::styleButton(m_cancel, theme::ButtonVariant::Ghost);
    m_cancel->setEnabled(false);
    numbers->addWidget(m_cancel);
    formLayout->addLayout(numbers);
    connect(m_start, &QPushButton::clicked, this, &BatchRunDialog::startRun);
    connect(m_cancel, &QPushButton::clicked, this, &BatchRunDialog::cancelRun);
    configLayout->addWidget(formPanel, 3);

    splitter->addWidget(config);

    // 下：结果表 + 输出详情。
    auto *resultsPanel = new QWidget(splitter);
    auto *resultsLayout = new QVBoxLayout(resultsPanel);
    resultsLayout->setContentsMargins(0, 0, 0, 0);
    resultsLayout->setSpacing(theme::kSpace2());
    m_progress = caption(tr("还没有执行"), resultsPanel);
    resultsLayout->addWidget(m_progress);
    auto *resultSplitter = new QSplitter(Qt::Vertical, resultsPanel);
    m_results = new QTableWidget(resultSplitter);
    m_results->setColumnCount(5);
    m_results->setHorizontalHeaderLabels({tr("主机"), tr("状态"), tr("退出码"), tr("耗时"), tr("输出")});
    m_results->verticalHeader()->setVisible(false);
    m_results->verticalHeader()->setDefaultSectionSize(24);
    m_results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_results->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_results->setColumnWidth(1, 76);
    m_results->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_results->setColumnWidth(2, 70);
    m_results->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_results->setColumnWidth(3, 80);
    m_results->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    connect(m_results, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        showResultDetails();
    });
    resultSplitter->addWidget(m_results);
    m_output = new QPlainTextEdit(resultSplitter);
    m_output->setReadOnly(true);
    m_output->setFont(theme::monoFont(9));
    m_output->setPlaceholderText(tr("选中一行看完整输出"));
    resultSplitter->addWidget(m_output);
    resultSplitter->setSizes({260, 140});
    resultsLayout->addWidget(resultSplitter, 1);
    splitter->addWidget(resultsPanel);
    splitter->setSizes({340, 340});
    layout->addWidget(splitter, 1);

    auto *footer = new QHBoxLayout;
    footer->addStretch(1);
    m_close = new QPushButton(tr("关闭"), this);
    theme::styleButton(m_close, theme::ButtonVariant::Ghost);
    connect(m_close, &QPushButton::clicked, this, &BatchRunDialog::reject);
    footer->addWidget(m_close);
    layout->addLayout(footer);
}

void BatchRunDialog::reloadHosts()
{
    m_hosts->clear();
    QHash<qint64, QString> groups;
    for (const ConnectionGroup &group : m_store->listGroups())
        groups.insert(group.id, group.name);
    for (const ConnectionProfile &profile : m_store->listProfiles()) {
        if (profile.protocol != ConnectionProtocol::Ssh)
            continue;
        auto *item = new QListWidgetItem(
            QStringLiteral("%1    %2").arg(profile.name, endpointFor(profile)), m_hosts);
        const QString group = groups.value(profile.groupId);
        if (!group.isEmpty())
            item->setToolTip(tr("分组：%1").arg(group));
        item->setData(kProfileIdRole, profile.id);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
    }
}

void BatchRunDialog::setAllChecked(bool checked)
{
    for (int i = 0; i < m_hosts->count(); ++i) {
        QListWidgetItem *item = m_hosts->item(i);
        if (!item->isHidden())
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }
}

QVector<qint64> BatchRunDialog::selectedProfileIds() const
{
    QVector<qint64> ids;
    for (int i = 0; i < m_hosts->count(); ++i) {
        const QListWidgetItem *item = m_hosts->item(i);
        if (item->checkState() == Qt::Checked)
            ids.append(item->data(kProfileIdRole).toLongLong());
    }
    return ids;
}

void BatchRunDialog::startRun()
{
    if (m_runner->isRunning())
        return;
    const QVector<qint64> ids = selectedProfileIds();
    if (ids.isEmpty()) {
        QMessageBox::warning(this, tr("批量执行"), tr("先勾选至少一台主机。"));
        return;
    }
    const QString command = m_command->toPlainText().trimmed();
    if (command.isEmpty()) {
        QMessageBox::warning(this, tr("批量执行"), tr("命令不能为空。"));
        return;
    }

    QString preview = command;
    if (preview.size() > 500)
        preview = preview.left(500) + QStringLiteral("…");
    if (QMessageBox::question(this, tr("确认批量执行"),
                              tr("将在 %1 台主机上执行：\n\n%2\n\n每台的退出码和输出会收集到下面的表里。继续吗？")
                                  .arg(ids.size())
                                  .arg(preview),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    QVector<BatchTarget> targets;
    for (qint64 id : ids) {
        const auto profile = m_store->findProfile(id);
        if (!profile.has_value())
            continue;
        BatchTarget target;
        target.name = profile->name;
        target.params = sshWorkerParamsFromSessionParams(
            sshSessionParamsFromProfile(*profile, m_store, m_credentials), m_credentials);
        targets.append(target);
    }
    if (targets.isEmpty()) {
        QMessageBox::warning(this, tr("批量执行"), tr("选中的连接都不在了。"));
        return;
    }

    QSettings().setValue(QStringLiteral("batch/concurrency"), m_concurrency->value());
    QSettings().setValue(QStringLiteral("batch/timeoutSeconds"), m_timeout->value());

    m_results->setRowCount(targets.size());
    for (int row = 0; row < targets.size(); ++row) {
        for (int column = 0; column < 5; ++column)
            m_results->setItem(row, column, new QTableWidgetItem);
        m_results->item(row, 0)->setText(targets.at(row).name);
        m_results->item(row, 1)->setText(stateText(BatchResult::State::Pending));
        m_results->item(row, 1)->setData(kResultIndexRole, row);
        m_results->item(row, 2)->setText(QStringLiteral("—"));
        m_results->item(row, 3)->setText(QStringLiteral("—"));
    }
    m_output->clear();

    m_hosts->setEnabled(false);
    m_filter->setEnabled(false);
    m_command->setEnabled(false);
    m_concurrency->setEnabled(false);
    m_timeout->setEnabled(false);
    m_start->setEnabled(false);
    m_cancel->setEnabled(true);
    m_progress->setText(tr("准备执行…"));
    m_runner->start(targets, command, m_concurrency->value(), m_timeout->value());
}

void BatchRunDialog::cancelRun()
{
    if (!m_runner->isRunning())
        return;
    m_runner->cancel();
    m_progress->setText(tr("已取消"));
}

void BatchRunDialog::updateResultRow(int index)
{
    const QVector<BatchResult> results = m_runner->results();
    if (index < 0 || index >= results.size() || index >= m_results->rowCount())
        return;
    const BatchResult &result = results.at(index);
    m_results->item(index, 1)->setText(stateText(result.state));
    m_results->item(index, 2)->setText(result.exitCode >= 0 ? QString::number(result.exitCode)
                                                            : QStringLiteral("—"));
    m_results->item(index, 3)->setText(result.durationMs > 0
                                           ? tr("%1 秒").arg(result.durationMs / 1000.0, 0, 'f', 1)
                                           : QStringLiteral("—"));
    QString preview = result.stdoutText.simplified();
    if (preview.isEmpty() && !result.error.isEmpty())
        preview = result.error.simplified();
    if (preview.size() > 120)
        preview = preview.left(120) + QStringLiteral("…");
    m_results->item(index, 4)->setText(preview);

    QColor color;
    if (result.state == BatchResult::State::Failed || result.state == BatchResult::State::Timeout)
        color = QColor(0xc0, 0x76, 0x5c);
    else if (result.state == BatchResult::State::Success)
        color = theme::accent700();
    else if (result.state == BatchResult::State::Running)
        color = theme::accent();
    if (color.isValid()) {
        for (int column = 1; column <= 4; ++column)
            m_results->item(index, column)->setForeground(color);
    }

    // 当前选中的就是这一行的话，详情跟着刷新。
    if (m_results->currentRow() == index)
        showResultDetails();
    m_progress->setText(tr("已完成 %1 / %2")
                            .arg([&results]() {
                                int done = 0;
                                for (const BatchResult &item : results) {
                                    if (item.state != BatchResult::State::Pending
                                        && item.state != BatchResult::State::Running)
                                        ++done;
                                }
                                return done;
                            }())
                            .arg(results.size()));
}

void BatchRunDialog::showResultDetails()
{
    const int row = m_results->currentRow();
    const QVector<BatchResult> results = m_runner->results();
    if (row < 0 || row >= results.size()) {
        m_output->clear();
        return;
    }
    const BatchResult &result = results.at(row);
    QString text = QStringLiteral("$ %1\n").arg(m_runner->command());
    if (!result.error.isEmpty())
        text += QStringLiteral("\n[错误] %1\n").arg(result.error);
    text += QStringLiteral("\n--- stdout ---\n") + result.stdoutText;
    if (!result.stderrText.isEmpty())
        text += QStringLiteral("\n--- stderr ---\n") + result.stderrText;
    if (result.truncated)
        text += tr("\n（输出过长，已截断）");
    if (result.state == BatchResult::State::Pending || result.state == BatchResult::State::Running)
        text = tr("这一台还没有结果。");
    m_output->setPlainText(text);
}

void BatchRunDialog::reject()
{
    if (m_runner->isRunning()) {
        if (QMessageBox::question(this, tr("批量执行"),
                                  tr("批量执行还在进行，关闭窗口会取消所有任务。继续吗？"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
        m_runner->cancel();
    }
    QDialog::reject();
}
