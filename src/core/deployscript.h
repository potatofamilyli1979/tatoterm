#pragma once

#include <QHash>
#include <QString>
#include <QVector>

#include "core/deployplan.h"

// 一台机器上一步的结果。status 是协议里的字符串：
//   plan:     OK / CHANGE / ERROR
//   apply:    CHANGED / SKIPPED / FAILED
//   rollback: RESTORED / REMOVED / STOPPED / SKIPPED / FAILED
struct DeployStepOutcome
{
    QString id;
    QString status;
    QString detail;
    // file：apply 前备份到哪、是不是这次新建的。
    QString backupPath;
    bool created = false;
    bool hasFileState = false;
    // service：apply 前的 active/enabled，回滚时用来恢复。
    bool wasActive = false;
    bool wasEnabled = false;
    bool hasServiceState = false;
};

// 生成三段可执行 shell（每台机器跑一段）：
//   plan   只读检查，输出 OK/CHANGE；
//   apply  先检查、需要才改，输出 CHANGED/SKIPPED，失败即中止；
//   rollback 按反向顺序撤销 apply 中 CHANGED 的步骤。
// 输出协议（detail/路径都 base64，避免换行/标记注入）：
//   @@TT_STEP <id> <status> <detail_b64>@@
//   @@TT_FILE <id> <backup_b64|-> <created 0|1>@@
//   @@TT_SERVICE <id> <wasActive 0|1> <wasEnabled 0|1>@@
//   @@TT_ABORT <message_b64>@@
QString deployPlanScript(const DeployPlan &plan);
QString deployApplyScript(const DeployPlan &plan);
QString deployRollbackScript(const DeployPlan &plan,
                             const QHash<QString, DeployStepOutcome> &applyOutcomes);

QVector<DeployStepOutcome> parseDeployOutput(const QString &output);
