#include "app/deployrunner.h"

#include <QSet>

namespace
{
bool isFailureStatus(const QString &status)
{
    return status == QLatin1String("FAILED") || status == QLatin1String("ERROR");
}

bool phaseAllowsStatus(DeployPhase phase, const QString &status)
{
    switch (phase) {
    case DeployPhase::Plan:
        return status == QLatin1String("OK") || status == QLatin1String("CHANGE");
    case DeployPhase::Apply:
        return status == QLatin1String("CHANGED") || status == QLatin1String("SKIPPED");
    case DeployPhase::Rollback:
        return status == QLatin1String("RESTORED") || status == QLatin1String("REMOVED")
               || status == QLatin1String("STOPPED") || status == QLatin1String("SKIPPED");
    case DeployPhase::Idle:
        break;
    }
    return false;
}
} // namespace

DeployRunner::DeployRunner(QObject *parent) : QObject(parent)
{
    m_batch = new BatchRunner(this);
    connect(m_batch, &BatchRunner::progress, this, [this](int done, int total) {
        emit progress(done, total);
    });
    connect(m_batch, &BatchRunner::resultUpdated, this, [this](int index) {
        const BatchResult result = m_batch->results().value(index);
        // 运行中的中间态不落结果；等终态再解析。
        if (result.state == BatchResult::State::Pending || result.state == BatchResult::State::Running)
            return;
        finalizeHost(index);
    });
    connect(m_batch, &BatchRunner::finished, this, [this]() {
        m_running = false;
        emit finished();
    });
}

void DeployRunner::setPlan(const DeployPlan &plan)
{
    if (plan.toJson() != m_plan.toJson()) {
        m_applyOutcomes.clear();
        m_applyTargets.clear();
        m_results.clear();
        m_phase = DeployPhase::Idle;
    }
    m_plan = plan;
}

bool DeployRunner::canRollback() const
{
    if (m_plan.steps.isEmpty())
        return false;
    for (const auto &host : m_applyOutcomes) {
        for (const DeployStepOutcome &outcome : host) {
            if (outcome.status == QLatin1String("CHANGED"))
                return true;
        }
    }
    return false;
}

void DeployRunner::resetResults(const QVector<BatchTarget> &targets)
{
    m_results.clear();
    m_results.reserve(targets.size());
    for (const BatchTarget &target : targets) {
        DeployHostResult result;
        result.name = target.name;
        m_results.append(result);
    }
}

void DeployRunner::startPlan(const QVector<BatchTarget> &targets, int concurrency, int timeoutSeconds)
{
    if (m_running)
        return;
    m_targets = targets;
    resetResults(targets);
    startBatch(DeployPhase::Plan, targets, deployPlanScript(m_plan), concurrency, timeoutSeconds);
}

void DeployRunner::startApply(const QVector<BatchTarget> &targets, int concurrency, int timeoutSeconds)
{
    if (m_running)
        return;
    m_targets = targets;
    // **不因为一次"全部 SKIPPED"的 apply 就把之前的回滚元数据清掉**：那些
    // 改动还在机器上，用户仍然应该能回滚。只有换了一批目标才重置；同一个
    // 步骤保留第一次的备份（回滚到最初状态，而不是回滚到上一次部署的版本）。
    bool sameTargets = m_applyTargets.size() == targets.size();
    for (int i = 0; sameTargets && i < targets.size(); ++i)
        sameTargets = m_applyTargets.at(i).name == targets.at(i).name;
    if (!sameTargets) {
        m_applyOutcomes.clear();
        m_applyOutcomes.resize(targets.size());
    }
    m_applyTargets = targets;
    resetResults(targets);
    startBatch(DeployPhase::Apply, targets, deployApplyScript(m_plan), concurrency, timeoutSeconds);
}

void DeployRunner::startRollback(int concurrency, int timeoutSeconds)
{
    if (m_running || !canRollback() || m_applyTargets.isEmpty())
        return;
    QVector<BatchTarget> targets = m_applyTargets;
    for (int i = 0; i < targets.size(); ++i) {
        targets[i].commandOverride = deployRollbackScript(
            m_plan, i < m_applyOutcomes.size() ? m_applyOutcomes.at(i) : QHash<QString, DeployStepOutcome>());
    }
    resetResults(targets);
    // commonCommand 留空：每台的 rollback 脚本在 commandOverride 里。
    startBatch(DeployPhase::Rollback, targets, QString(), concurrency, timeoutSeconds);
}

void DeployRunner::startBatch(DeployPhase phase, const QVector<BatchTarget> &targets,
                              const QString &commonCommand, int concurrency, int timeoutSeconds)
{
    m_phase = phase;
    m_concurrency = concurrency;
    m_timeoutSeconds = timeoutSeconds;
    m_running = true;
    emit phaseStarted(phase);
    m_batch->start(targets, commonCommand, concurrency, timeoutSeconds);
}

void DeployRunner::cancel()
{
    if (!m_running)
        return;
    m_batch->cancel();
    m_running = false;
}

void DeployRunner::finalizeHost(int index)
{
    if (index < 0 || index >= m_results.size())
        return;
    const BatchResult batch = m_batch->results().value(index);
    DeployHostResult &host = m_results[index];
    host.finished = true;
    host.rawOutput = batch.stdoutText;
    host.rawError = batch.stderrText;
    host.outcomes = parseDeployOutput(batch.stdoutText);

    // 脚本中止（或连接失败）时，后面的步骤不会有标记；补成"未执行"，
    // 界面上能看出整份计划走到哪一步。
    QSet<QString> seen;
    for (const DeployStepOutcome &outcome : host.outcomes)
        seen.insert(outcome.id);
    const bool scriptOk = batch.state == BatchResult::State::Success && batch.exitCode == 0
                          && !batch.truncated;
    for (const DeployStep &step : m_plan.steps) {
        if (!seen.contains(step.id)) {
            DeployStepOutcome outcome;
            outcome.id = step.id;
            outcome.status = QStringLiteral("NOTRUN");
            outcome.detail = scriptOk ? tr("没有返回结果") : tr("前一步失败或连接中断，未执行");
            host.outcomes.append(outcome);
        }
    }

    host.ok = scriptOk;
    if (batch.state != BatchResult::State::Success) {
        host.error = batch.error.isEmpty() ? tr("连接失败") : batch.error;
    } else if (batch.exitCode != 0) {
        host.error = tr("脚本退出码 %1").arg(batch.exitCode);
    } else if (batch.truncated) {
        host.error = tr("输出过长被截断");
    }
    for (const DeployStepOutcome &outcome : host.outcomes) {
        if (outcome.status == QLatin1String("NOTRUN"))
            host.ok = false;
        if (isFailureStatus(outcome.status)) {
            host.ok = false;
            if (host.error.isEmpty())
                host.error = outcome.detail;
        } else if (!phaseAllowsStatus(m_phase, outcome.status)) {
            host.ok = false;
            if (host.error.isEmpty())
                host.error = tr("步骤 %1 返回了意外状态 %2").arg(outcome.id, outcome.status);
        }
    }

    if (m_phase == DeployPhase::Apply && index < m_applyOutcomes.size()) {
        for (const DeployStepOutcome &outcome : host.outcomes) {
            if (outcome.status == QLatin1String("CHANGED")
                && !m_applyOutcomes[index].contains(outcome.id))
                m_applyOutcomes[index].insert(outcome.id, outcome);
        }
    } else if (m_phase == DeployPhase::Rollback && index < m_applyOutcomes.size()) {
        // 已经撤销成功的步骤不要再留着回滚元数据；否则下一次 apply 会拿
        // 旧的"文件是这次新建的"去回滚一个已存在文件（实测：恢复成空）。
        for (const DeployStepOutcome &outcome : host.outcomes) {
            if (outcome.status == QLatin1String("RESTORED") || outcome.status == QLatin1String("REMOVED")
                || outcome.status == QLatin1String("STOPPED"))
                m_applyOutcomes[index].remove(outcome.id);
        }
    }
    emit hostUpdated(index);
}
