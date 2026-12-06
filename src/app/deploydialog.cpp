#include "app/deploydialog.h"

#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include "app/deployaidialog.h"
#include "app/sshparams.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "style/theme.h"

namespace
{
constexpr int kProfileIdRole = Qt::UserRole + 1;

QLabel *caption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                 .arg(theme::cssRgba(theme::textAlpha(65))));
    });
    return label;
}

QString stateLabel(const QString &status)
{
    if (status.isEmpty())
        return QCoreApplication::translate("DeployDialog", "等待中");
    if (status == QLatin1String("OK"))
        return QCoreApplication::translate("DeployDialog", "已满足");
    if (status == QLatin1String("CHANGE"))
        return QCoreApplication::translate("DeployDialog", "待变更");
    if (status == QLatin1String("CHANGED"))
        return QCoreApplication::translate("DeployDialog", "已变更");
    if (status == QLatin1String("SKIPPED"))
        return QCoreApplication::translate("DeployDialog", "已跳过");
    if (status == QLatin1String("FAILED") || status == QLatin1String("ERROR"))
        return QCoreApplication::translate("DeployDialog", "失败");
    if (status == QLatin1String("NOTRUN"))
        return QCoreApplication::translate("DeployDialog", "未执行");
    if (status == QLatin1String("RESTORED"))
        return QCoreApplication::translate("DeployDialog", "已恢复");
    if (status == QLatin1String("REMOVED"))
        return QCoreApplication::translate("DeployDialog", "已删除");
    if (status == QLatin1String("STOPPED"))
        return QCoreApplication::translate("DeployDialog", "已停止");
    return status;
}

QColor statusColor(const QString &status)
{
    if (status == QLatin1String("FAILED") || status == QLatin1String("ERROR"))
        return QColor(0xc0, 0x76, 0x5c);
    if (status == QLatin1String("CHANGE") || status == QLatin1String("CHANGED")
        || status == QLatin1String("RESTORED") || status == QLatin1String("REMOVED")
        || status == QLatin1String("STOPPED"))
        return theme::accent();
    if (status == QLatin1String("SKIPPED") || status == QLatin1String("NOTRUN"))
        return theme::textAlpha(55);
    return {};
}

QString hostLabel(const DeployHostResult &host)
{
    if (!host.finished)
        return QCoreApplication::translate("DeployDialog", "运行中…");
    if (host.ok)
        return QCoreApplication::translate("DeployDialog", "成功");
    return QCoreApplication::translate("DeployDialog", "有失败");
}
} // namespace

DeployDialog::DeployDialog(ProfileStore *store, CredentialStore *credentials, QWidget *parent)
    : FramelessDialog(parent), m_store(store), m_credentials(credentials)
{
    setWindowTitle(tr("部署"));
    setFixedSize(1000, 820);
    m_runner = new DeployRunner(this);
    buildUi();
    reloadHosts();
    loadSample();

    connect(m_runner, &DeployRunner::phaseStarted, this, [this](DeployPhase phase) {
        m_running = true;
        m_status->setText(phase == DeployPhase::Plan     ? tr("正在生成计划…")
                          : phase == DeployPhase::Apply  ? tr("正在执行…")
                                                         : tr("正在回滚…"));
        refreshButtons();
        rebuildResults();
    });
    connect(m_runner, &DeployRunner::hostUpdated, this, [this](int) {
        rebuildResults();
    });
    connect(m_runner, &DeployRunner::progress, this, [this](int done, int total) {
        if (m_running)
            m_status->setText(tr("进行中：%1 / %2").arg(done).arg(total));
    });
    connect(m_runner, &DeployRunner::finished, this, &DeployDialog::onRunnerFinished);
}

void DeployDialog::buildUi()
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = caption(tr("写一份部署计划（JSON），生成计划看差异，再执行。apply 是幂等的："
                            "已经满足的步骤会跳过；回滚按 apply 的反向顺序恢复文件和服务的原状态。"),
                         this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *splitter = new QSplitter(Qt::Vertical, this);

    // 上半：计划 + 主机。
    auto *top = new QWidget(splitter);
    auto *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(theme::kSpace3());

    auto *planPanel = new QWidget(top);
    auto *planLayout = new QVBoxLayout(planPanel);
    planLayout->setContentsMargins(0, 0, 0, 0);
    planLayout->setSpacing(theme::kSpace2());
    auto *planTitle = new QHBoxLayout;
    planTitle->addWidget(caption(tr("部署计划 JSON"), planPanel));
    planTitle->addStretch(1);
    auto *sample = new QPushButton(tr("示例"), planPanel);
    theme::styleButton(sample, theme::ButtonVariant::Ghost);
    auto *open = new QPushButton(tr("打开…"), planPanel);
    theme::styleButton(open, theme::ButtonVariant::Ghost);
    auto *save = new QPushButton(tr("保存…"), planPanel);
    theme::styleButton(save, theme::ButtonVariant::Ghost);
    planTitle->addWidget(sample);
    planTitle->addWidget(open);
    planTitle->addWidget(save);
    planLayout->addLayout(planTitle);
    m_editor = new QPlainTextEdit(planPanel);
    m_editor->setFont(theme::monoFont(9));
    planLayout->addWidget(m_editor, 1);
    connect(sample, &QPushButton::clicked, this, &DeployDialog::loadSample);
    connect(open, &QPushButton::clicked, this, &DeployDialog::openPlanFile);
    connect(save, &QPushButton::clicked, this, &DeployDialog::savePlanFile);
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this]() { refreshButtons(); });
    topLayout->addWidget(planPanel, 3);

    auto *hostPanel = new QWidget(top);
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
    auto *concurrencyLabel = caption(tr("并发"), hostPanel);
    auto *concurrency = new QSpinBox(hostPanel);
    concurrency->setObjectName(QStringLiteral("DeployConcurrency"));
    concurrency->setRange(1, 8);
    concurrency->setValue(QSettings().value(QStringLiteral("deploy/concurrency"), 4).toInt());
    auto *timeoutLabel = caption(tr("超时"), hostPanel);
    auto *timeout = new QSpinBox(hostPanel);
    timeout->setObjectName(QStringLiteral("DeployTimeout"));
    timeout->setRange(10, 1800);
    timeout->setSuffix(tr(" 秒"));
    timeout->setValue(QSettings().value(QStringLiteral("deploy/timeoutSeconds"), 120).toInt());
    connect(all, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < m_hosts->count(); ++i) {
            if (!m_hosts->item(i)->isHidden())
                m_hosts->item(i)->setCheckState(Qt::Checked);
        }
    });
    connect(none, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < m_hosts->count(); ++i)
            m_hosts->item(i)->setCheckState(Qt::Unchecked);
    });
    selectRow->addWidget(all);
    selectRow->addWidget(none);
    selectRow->addStretch(1);
    hostLayout->addLayout(selectRow);
    // 并发/超时单独一行：主机面板只有 2/5 宽，和全选挤一行会把超时框切掉。
    auto *numbersRow = new QHBoxLayout;
    numbersRow->addWidget(concurrencyLabel);
    numbersRow->addWidget(concurrency);
    numbersRow->addSpacing(theme::kSpace3());
    numbersRow->addWidget(timeoutLabel);
    numbersRow->addWidget(timeout);
    numbersRow->addStretch(1);
    hostLayout->addLayout(numbersRow);
    connect(m_hosts, &QListWidget::itemChanged, this, [this]() { refreshButtons(); });
    topLayout->addWidget(hostPanel, 2);
    splitter->addWidget(top);

    // 下半：结果树 + 原始输出。
    auto *bottom = new QWidget(splitter);
    auto *bottomLayout = new QVBoxLayout(bottom);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(theme::kSpace2());
    m_status = caption(tr("还没有生成计划"), bottom);
    bottomLayout->addWidget(m_status);
    auto *resultSplitter = new QSplitter(Qt::Vertical, bottom);
    m_results = new QTreeWidget(resultSplitter);
    m_results->setColumnCount(4);
    m_results->setHeaderLabels({tr("主机"), tr("步骤"), tr("状态"), tr("详情")});
    m_results->setAlternatingRowColors(false);
    m_results->setRootIsDecorated(true);
    m_results->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_results->setColumnWidth(0, 200);
    m_results->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_results->setColumnWidth(1, 220);
    m_results->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_results->setColumnWidth(2, 90);
    m_results->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    connect(m_results, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *, QTreeWidgetItem *) {
        showDetails();
    });
    resultSplitter->addWidget(m_results);
    m_output = new QPlainTextEdit(resultSplitter);
    m_output->setReadOnly(true);
    m_output->setFont(theme::monoFont(9));
    m_output->setPlaceholderText(tr("选中一台主机看远端原始输出"));
    resultSplitter->addWidget(m_output);
    resultSplitter->setSizes({320, 120});
    bottomLayout->addWidget(resultSplitter, 1);
    splitter->addWidget(bottom);
    splitter->setSizes({420, 300});
    layout->addWidget(splitter, 1);

    auto *footer = new QHBoxLayout;
    auto *ai = new QPushButton(tr("AI 生成…"), this);
    theme::styleButton(ai, theme::ButtonVariant::Ghost);
    ai->setToolTip(tr("用自然语言描述需求，AI 生成 JSON 计划；只生成，不执行"));
    connect(ai, &QPushButton::clicked, this, &DeployDialog::generateWithAi);
    m_planButton = new QPushButton(tr("生成计划"), this);
    theme::styleButton(m_planButton, theme::ButtonVariant::Secondary);
    m_applyButton = new QPushButton(tr("执行"), this);
    theme::styleButton(m_applyButton, theme::ButtonVariant::Primary);
    m_rollbackButton = new QPushButton(tr("回滚"), this);
    theme::styleButton(m_rollbackButton, theme::ButtonVariant::Ghost);
    m_cancelButton = new QPushButton(tr("取消"), this);
    theme::styleButton(m_cancelButton, theme::ButtonVariant::Ghost);
    m_closeButton = new QPushButton(tr("关闭"), this);
    theme::styleButton(m_closeButton, theme::ButtonVariant::Ghost);
    connect(m_planButton, &QPushButton::clicked, this, &DeployDialog::startPlan);
    connect(m_applyButton, &QPushButton::clicked, this, &DeployDialog::startApply);
    connect(m_rollbackButton, &QPushButton::clicked, this, &DeployDialog::startRollback);
    connect(m_cancelButton, &QPushButton::clicked, this, &DeployDialog::cancelRun);
    connect(m_closeButton, &QPushButton::clicked, this, &DeployDialog::reject);
    footer->addWidget(ai);
    footer->addWidget(m_planButton);
    footer->addWidget(m_applyButton);
    footer->addWidget(m_rollbackButton);
    footer->addStretch(1);
    footer->addWidget(m_cancelButton);
    footer->addWidget(m_closeButton);
    layout->addLayout(footer);

    refreshButtons();
}

void DeployDialog::reloadHosts()
{
    m_hosts->clear();
    for (const ConnectionProfile &profile : m_store->listProfiles()) {
        if (profile.protocol != ConnectionProtocol::Ssh)
            continue;
        auto *item = new QListWidgetItem(
            QStringLiteral("%1    %2").arg(profile.name,
                                           profile.username.isEmpty()
                                               ? profile.host
                                               : QStringLiteral("%1@%2").arg(profile.username, profile.host)),
            m_hosts);
        item->setData(kProfileIdRole, profile.id);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
    }
}

void DeployDialog::loadSample()
{
    m_editor->setPlainText(QString::fromUtf8(
        QJsonDocument(DeployPlan::sample().toJson()).toJson(QJsonDocument::Indented)));
    m_status->setText(tr("示例只写 /tmp，不会装包或动服务。"));
    refreshButtons();
}

void DeployDialog::openPlanFile()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("打开部署计划"), QString(),
                                                      tr("JSON 文件 (*.json);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("部署"), tr("打不开 %1").arg(path));
        return;
    }
    m_editor->setPlainText(QString::fromUtf8(file.readAll()));
    refreshButtons();
}

void DeployDialog::savePlanFile()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("保存部署计划"), QStringLiteral("deploy.json"),
                                                      tr("JSON 文件 (*.json)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, tr("部署"), tr("写不了 %1").arg(path));
        return;
    }
    file.write(m_editor->toPlainText().toUtf8());
}

bool DeployDialog::loadPlan(DeployPlan *plan, QString *error) const
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(m_editor->toPlainText().toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = tr("JSON 解析失败（第 %1 字节）：%2").arg(parseError.offset).arg(parseError.errorString());
        return false;
    }
    if (!document.isObject()) {
        *error = tr("部署计划必须是一个 JSON 对象。");
        return false;
    }
    const DeployPlan parsed = DeployPlan::fromJson(document.object(), error);
    if (!error->isEmpty())
        return false;
    *plan = parsed;
    return true;
}

QString DeployDialog::canonicalPlan() const
{
    DeployPlan plan;
    QString error;
    if (!loadPlan(&plan, &error))
        return {};
    return QString::fromUtf8(QJsonDocument(plan.toJson()).toJson(QJsonDocument::Compact));
}

QSet<qint64> DeployDialog::selectedIds() const
{
    QSet<qint64> ids;
    for (int i = 0; i < m_hosts->count(); ++i) {
        const QListWidgetItem *item = m_hosts->item(i);
        if (item->checkState() == Qt::Checked)
            ids.insert(item->data(kProfileIdRole).toLongLong());
    }
    return ids;
}

QVector<BatchTarget> DeployDialog::selectedTargets(QString *error) const
{
    QVector<BatchTarget> targets;
    for (qint64 id : selectedIds()) {
        const auto profile = m_store->findProfile(id);
        if (!profile.has_value())
            continue;
        BatchTarget target;
        target.name = profile->name;
        target.params = sshWorkerParamsFromSessionParams(
            sshSessionParamsFromProfile(*profile, m_store, m_credentials), m_credentials);
        targets.append(target);
    }
    if (targets.isEmpty())
        *error = tr("至少勾选一台 SSH 主机。");
    return targets;
}

QString DeployDialog::phaseText() const
{
    switch (m_runner->phase()) {
    case DeployPhase::Plan:
        return tr("计划");
    case DeployPhase::Apply:
        return tr("执行");
    case DeployPhase::Rollback:
        return tr("回滚");
    case DeployPhase::Idle:
        break;
    }
    return tr("部署");
}

int DeployDialog::plannedChangeCount() const
{
    int count = 0;
    for (const DeployHostResult &host : m_runner->results()) {
        for (const DeployStepOutcome &outcome : host.outcomes) {
            if (outcome.status == QLatin1String("CHANGE"))
                ++count;
        }
    }
    return count;
}

void DeployDialog::refreshButtons()
{
    const bool busy = m_running || m_runner->isRunning();
    const QSet<qint64> ids = selectedIds();
    const QString canonical = canonicalPlan();
    const bool planned = !m_plannedCanonical.isEmpty() && m_plannedCanonical == canonical
                         && m_plannedHosts == ids;

    m_editor->setEnabled(!busy);
    m_hosts->setEnabled(!busy);
    m_filter->setEnabled(!busy);
    if (auto *box = findChild<QSpinBox *>(QStringLiteral("DeployConcurrency")))
        box->setEnabled(!busy);
    if (auto *box = findChild<QSpinBox *>(QStringLiteral("DeployTimeout")))
        box->setEnabled(!busy);
    m_planButton->setEnabled(!busy);
    m_applyButton->setEnabled(!busy && planned && !canonical.isEmpty());
    m_planButton->setToolTip(planned ? tr("计划已生成；执行前如果改了计划或主机，需要重新生成。")
                                     : tr("先对当前计划和主机生成一次只读计划。"));
    m_rollbackButton->setEnabled(!busy && m_runner->canRollback());
    m_cancelButton->setEnabled(busy);
}

void DeployDialog::generateWithAi()
{
    const QSet<qint64> ids = selectedIds();
    if (ids.isEmpty()) {
        QMessageBox::warning(this, tr("部署"), tr("先勾选至少一台主机，AI 需要知道目标环境。"));
        return;
    }
    QStringList lines;
    for (qint64 id : ids) {
        const auto profile = m_store->findProfile(id);
        if (!profile.has_value())
            continue;
        QString line = QStringLiteral("- %1 (%2@%3)").arg(profile->name, profile->username, profile->host);
        if (const auto facts = m_store->hostFacts(id); facts.has_value() && facts->isValid()) {
            QStringList details;
            if (!facts->prettyName.isEmpty())
                details << facts->prettyName;
            if (!facts->arch.isEmpty())
                details << facts->arch;
            if (!facts->packageManager.isEmpty())
                details << facts->packageManager;
            if (!facts->init.isEmpty())
                details << facts->init;
            if (facts->isContainer)
                details << QStringLiteral("container");
            if (!details.isEmpty())
                line += QStringLiteral(": ") + details.join(QStringLiteral(", "));
        } else {
            line += tr(": 还没有系统探测信息");
        }
        lines.append(line);
    }

    DeployAiDialog dialog(m_credentials, lines.join(QLatin1Char('\n')), this);
    connect(&dialog, &DeployAiDialog::settingsRequested, this, [this]() {
        // 先把"用户要去设置"告诉连接管理器，再把部署面板关掉——设置窗口
        // 在部署面板 exec() 返回之后才开，否则会被模态窗口挡住没法交互。
        emit aiSettingsRequested();
        QTimer::singleShot(0, this, &DeployDialog::reject);
    });
    if (dialog.exec() != QDialog::Accepted)
        return;
    const DeployPlan plan = dialog.acceptedPlan();
    m_editor->setPlainText(QString::fromUtf8(
        QJsonDocument(plan.toJson()).toJson(QJsonDocument::Indented)));
    m_plannedCanonical.clear();
    m_plannedHosts.clear();
    m_status->setText(tr("AI 计划已填入；先检查 JSON，再点「生成计划」。"));
    refreshButtons();
}

void DeployDialog::startPlan()
{
    if (m_running)
        return;
    DeployPlan plan;
    QString error;
    if (!loadPlan(&plan, &error)) {
        QMessageBox::warning(this, tr("部署计划有误"), error);
        return;
    }
    const QVector<BatchTarget> targets = selectedTargets(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("部署"), error);
        return;
    }
    m_plannedCanonical.clear();
    m_plannedHosts.clear();
    m_runner->setPlan(plan);
    m_runner->startPlan(targets, findChild<QSpinBox *>(QStringLiteral("DeployConcurrency"))->value(),
                        findChild<QSpinBox *>(QStringLiteral("DeployTimeout"))->value());
    m_running = true;
    m_status->setText(tr("正在生成计划…"));
    rebuildResults();
    refreshButtons();
}

void DeployDialog::startApply()
{
    if (m_running)
        return;
    DeployPlan plan;
    QString error;
    if (!loadPlan(&plan, &error)) {
        QMessageBox::warning(this, tr("部署计划有误"), error);
        return;
    }
    const QVector<BatchTarget> targets = selectedTargets(&error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("部署"), error);
        return;
    }
    if (m_plannedCanonical.isEmpty() || m_plannedCanonical != canonicalPlan()
        || m_plannedHosts != selectedIds()) {
        QMessageBox::warning(this, tr("部署"), tr("先对当前这份计划和这批主机生成一次计划，再执行。"));
        return;
    }
    const int changes = plannedChangeCount();
    if (QMessageBox::question(
            this, tr("确认执行部署"),
            tr("将在 %1 台主机上执行「%2」。\n计划里有 %3 项待变更；已经满足的步骤会跳过。\n\n继续吗？")
                .arg(targets.size())
                .arg(plan.name)
                .arg(changes),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    QSettings().setValue(QStringLiteral("deploy/concurrency"),
                         findChild<QSpinBox *>(QStringLiteral("DeployConcurrency"))->value());
    QSettings().setValue(QStringLiteral("deploy/timeoutSeconds"),
                         findChild<QSpinBox *>(QStringLiteral("DeployTimeout"))->value());
    m_runner->setPlan(plan);
    m_runner->startApply(targets, findChild<QSpinBox *>(QStringLiteral("DeployConcurrency"))->value(),
                         findChild<QSpinBox *>(QStringLiteral("DeployTimeout"))->value());
    m_running = true;
    m_status->setText(tr("正在执行…"));
    rebuildResults();
    refreshButtons();
}

void DeployDialog::startRollback()
{
    if (m_running || !m_runner->canRollback())
        return;
    if (QMessageBox::question(this, tr("确认回滚"),
                              tr("按反向顺序撤销上次执行里真正改过的步骤：文件从备份恢复、"
                                 "新建文件删除、包卸载、服务恢复原来的启动状态。\n\n继续吗？"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    m_runner->startRollback(findChild<QSpinBox *>(QStringLiteral("DeployConcurrency"))->value(),
                            findChild<QSpinBox *>(QStringLiteral("DeployTimeout"))->value());
    m_running = true;
    m_status->setText(tr("正在回滚…"));
    rebuildResults();
    refreshButtons();
}

void DeployDialog::cancelRun()
{
    m_runner->cancel();
    m_running = false;
    m_status->setText(tr("已取消"));
    refreshButtons();
}

void DeployDialog::onRunnerFinished()
{
    m_running = false;
    const DeployPhase phase = m_runner->phase();
    if (phase == DeployPhase::Plan) {
        bool allOk = !m_runner->results().isEmpty();
        for (const DeployHostResult &host : m_runner->results())
            allOk = allOk && host.finished && host.ok;
        if (allOk) {
            m_plannedCanonical = canonicalPlan();
            m_plannedHosts = selectedIds();
            m_status->setText(tr("计划完成：%1 台，%2 项待变更。")
                                  .arg(m_runner->results().size())
                                  .arg(plannedChangeCount()));
        } else {
            m_plannedCanonical.clear();
            m_plannedHosts.clear();
            m_status->setText(tr("计划里有主机失败，修好后重新生成计划。"));
        }
    } else if (phase == DeployPhase::Apply) {
        if (m_runner->canRollback())
            m_appliedCanonical = canonicalPlan();
        int ok = 0;
        for (const DeployHostResult &host : m_runner->results()) {
            if (host.ok)
                ++ok;
        }
        m_status->setText(tr("执行完成：%1 / %2 台成功。").arg(ok).arg(m_runner->results().size()));
    } else if (phase == DeployPhase::Rollback) {
        int ok = 0;
        for (const DeployHostResult &host : m_runner->results()) {
            if (host.ok)
                ++ok;
        }
        m_status->setText(tr("回滚完成：%1 / %2 台成功。").arg(ok).arg(m_runner->results().size()));
    }
    rebuildResults();
    refreshButtons();
}

void DeployDialog::rebuildResults()
{
    m_results->clear();
    const QVector<DeployHostResult> hosts = m_runner->results();
    if (hosts.isEmpty())
        return;
    for (int i = 0; i < hosts.size(); ++i) {
        const DeployHostResult &host = hosts.at(i);
        auto *hostItem = new QTreeWidgetItem(m_results);
        hostItem->setText(0, host.name);
        hostItem->setText(2, hostLabel(host));
        hostItem->setData(0, Qt::UserRole, i);
        if (!host.finished)
            hostItem->setForeground(2, theme::accent());
        else if (!host.ok)
            hostItem->setForeground(2, QColor(0xc0, 0x76, 0x5c));
        if (!host.error.isEmpty())
            hostItem->setToolTip(2, host.error);
        for (const DeployStep &step : m_runner->plan().steps) {
            auto *stepItem = new QTreeWidgetItem(hostItem);
            stepItem->setText(1, step.id + (step.description.isEmpty() ? QString()
                                                                      : QStringLiteral(" · ") + step.description));
            DeployStepOutcome outcome;
            bool found = false;
            for (const DeployStepOutcome &candidate : host.outcomes) {
                if (candidate.id == step.id) {
                    outcome = candidate;
                    found = true;
                    break;
                }
            }
            const QString status = found ? outcome.status : QString();
            stepItem->setText(2, stateLabel(status));
            stepItem->setText(3, found ? outcome.detail : QString());
            const QColor color = statusColor(status);
            if (color.isValid())
                stepItem->setForeground(2, color);
        }
        hostItem->setExpanded(true);
    }
    if (m_results->topLevelItemCount() > 0 && m_results->currentItem() == nullptr)
        m_results->setCurrentItem(m_results->topLevelItem(0));
}

void DeployDialog::showDetails()
{
    QTreeWidgetItem *item = m_results->currentItem();
    if (item == nullptr) {
        m_output->clear();
        return;
    }
    QTreeWidgetItem *hostItem = item->parent() != nullptr ? item->parent() : item;
    const int index = hostItem->data(0, Qt::UserRole).toInt();
    const QVector<DeployHostResult> hosts = m_runner->results();
    if (index < 0 || index >= hosts.size()) {
        m_output->clear();
        return;
    }
    const DeployHostResult &host = hosts.at(index);
    QString text;
    if (!host.error.isEmpty())
        text += tr("[错误] %1\n\n").arg(host.error);
    text += tr("--- 远端输出 ---\n") + host.rawOutput;
    if (!host.rawError.isEmpty())
        text += tr("\n--- 远端 stderr ---\n") + host.rawError;
    m_output->setPlainText(text);
}

void DeployDialog::reject()
{
    if (m_running || m_runner->isRunning()) {
        if (QMessageBox::question(this, tr("部署"), tr("部署任务还在进行，关闭会取消。继续吗？"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
        m_runner->cancel();
    }
    QDialog::reject();
}
