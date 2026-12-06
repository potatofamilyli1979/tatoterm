#pragma once

#include <QSet>
#include <QString>

#include "app/framelessdialog.h"
#include "app/deployrunner.h"

class ProfileStore;
class CredentialStore;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QLabel;

// 部署面板：左边/上面是计划 JSON，主机多选，下面按主机 × 步骤展示
// plan/apply/rollback 结果。
//
// 安全约束：
//  - 必须先对**当前这份计划 + 当前这批主机**成功生成计划，才能执行；
//  - 执行/回滚前二次确认；
//  - 关闭正在跑的任务要确认，会先取消。
class DeployDialog : public FramelessDialog
{
    Q_OBJECT

public:
    DeployDialog(ProfileStore *store, CredentialStore *credentials, QWidget *parent = nullptr);

signals:
    // AI 对话框里点了"去设置"。连接管理器在部署面板关掉之后再开设置窗口
    // （模态对话框里再开一个模态窗口没法交互）。
    void aiSettingsRequested();

protected:
    void reject() override;

private:
    void buildUi();
    void reloadHosts();
    void loadSample();
    void openPlanFile();
    void savePlanFile();
    void startPlan();
    void startApply();
    void startRollback();
    void cancelRun();
    void generateWithAi();
    void onRunnerFinished();
    void refreshButtons();
    void rebuildResults();
    void showDetails();
    bool loadPlan(DeployPlan *plan, QString *error) const;
    QVector<BatchTarget> selectedTargets(QString *error) const;
    QSet<qint64> selectedIds() const;
    QString canonicalPlan() const;
    QString phaseText() const;
    int plannedChangeCount() const;

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    DeployRunner *m_runner = nullptr;

    QPlainTextEdit *m_editor = nullptr;
    QLineEdit *m_filter = nullptr;
    QListWidget *m_hosts = nullptr;
    QTreeWidget *m_results = nullptr;
    QPlainTextEdit *m_output = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_planButton = nullptr;
    QPushButton *m_applyButton = nullptr;
    QPushButton *m_rollbackButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QPushButton *m_closeButton = nullptr;

    // 上一轮成功 plan 的规范化 JSON + 主机集合；apply 必须和它们一致。
    QString m_plannedCanonical;
    QSet<qint64> m_plannedHosts;
    // 最近一次 apply 的计划（回滚由 DeployRunner 里记住的 plan/元数据驱动）。
    QString m_appliedCanonical;
    bool m_running = false;
};
