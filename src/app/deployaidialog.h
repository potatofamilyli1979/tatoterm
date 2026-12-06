#pragma once

#include "app/framelessdialog.h"
#include "core/deployplan.h"

class AiClient;
class CredentialStore;
class QLabel;
class QPlainTextEdit;
class QPushButton;

// AI 生成部署计划：用户描述需求 + 目标机 facts，模型流式返回 JSON。
// 只生成；"使用这个计划"只是把 JSON 填回部署面板，之后仍然是正常的
// 生成计划 → 二次确认 → apply 流程。
class DeployAiDialog : public FramelessDialog
{
    Q_OBJECT

public:
    DeployAiDialog(CredentialStore *credentials, const QString &targetFacts, QWidget *parent = nullptr);

    DeployPlan acceptedPlan() const { return m_acceptedPlan; }

signals:
    // 用户要去设置里填 AI 接口/模型/key。调用方应在当前对话框关掉之后再
    // 打开设置窗口（模态嵌套没法交互）。
    void settingsRequested();

protected:
    void reject() override;

private:
    void buildUi();
    void refreshConfiguration();
    void startGeneration();
    void stopGeneration();
    void onFinished();
    void usePlan();

    CredentialStore *m_credentials = nullptr;
    QString m_targetFacts;
    AiClient *m_client = nullptr;
    QLabel *m_banner = nullptr;
    QLabel *m_status = nullptr;
    QPlainTextEdit *m_request = nullptr;
    QPlainTextEdit *m_facts = nullptr;
    QPlainTextEdit *m_output = nullptr;
    QPushButton *m_generate = nullptr;
    QPushButton *m_stop = nullptr;
    QPushButton *m_use = nullptr;
    QPushButton *m_close = nullptr;
    QPushButton *m_settings = nullptr;
    DeployPlan m_acceptedPlan;
    DeployPlan m_parsedPlan;
    bool m_parsed = false;
    bool m_streaming = false;
};
