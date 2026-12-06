#pragma once

#include <QHash>
#include <QObject>
#include <QVector>

#include "app/batchrunner.h"
#include "core/deployplan.h"
#include "core/deployscript.h"

enum class DeployPhase { Idle, Plan, Apply, Rollback };

struct DeployHostResult
{
    QString name;
    bool finished = false;
    bool ok = false;
    QString error;
    QString rawOutput;
    QString rawError;
    QVector<DeployStepOutcome> outcomes;
};

// 部署引擎：plan / apply / rollback 三个阶段都通过 BatchRunner 的 exec
// 通道跑同一段（apply 时每台可能不同）的 shell。结果按主机聚合。
//
// plan 只读；apply 只对 CHANGED 的步骤记录回滚元数据（文件备份路径、
// 服务原状态）；rollback 按这些元数据反向生成脚本，**只回滚 apply 中真正
// 改过的步骤**。
class DeployRunner : public QObject
{
    Q_OBJECT

public:
    explicit DeployRunner(QObject *parent = nullptr);

    // 计划变了就丢掉旧的回滚元数据（步骤 id/内容可能对不上）。
    void setPlan(const DeployPlan &plan);
    const DeployPlan &plan() const { return m_plan; }

    bool isRunning() const { return m_running; }
    DeployPhase phase() const { return m_phase; }
    QVector<DeployHostResult> results() const { return m_results; }
    bool canRollback() const;

    // 先 plan、再 apply。apply 会清掉上一轮的回滚元数据。
    void startPlan(const QVector<BatchTarget> &targets, int concurrency, int timeoutSeconds);
    void startApply(const QVector<BatchTarget> &targets, int concurrency, int timeoutSeconds);
    // 回滚用 apply 时记住的那批目标，不接受新的目标列表（否则备份对不上）。
    void startRollback(int concurrency, int timeoutSeconds);
    void cancel();

signals:
    void phaseStarted(DeployPhase phase);
    void hostUpdated(int index);
    void progress(int finished, int total);
    void finished();

private:
    void startBatch(DeployPhase phase, const QVector<BatchTarget> &targets, const QString &commonCommand,
                    int concurrency, int timeoutSeconds);
    void finalizeHost(int index);
    void resetResults(const QVector<BatchTarget> &targets);

    DeployPlan m_plan;
    BatchRunner *m_batch = nullptr;
    DeployPhase m_phase = DeployPhase::Idle;
    bool m_running = false;
    QVector<BatchTarget> m_targets;      // plan/apply 当前这批
    QVector<BatchTarget> m_applyTargets; // 回滚要对的那批
    QVector<DeployHostResult> m_results;
    QVector<QHash<QString, DeployStepOutcome>> m_applyOutcomes;
    int m_concurrency = 4;
    int m_timeoutSeconds = 120;
};
