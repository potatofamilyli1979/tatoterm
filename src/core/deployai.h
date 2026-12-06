#pragma once

#include <QString>

#include "core/deployplan.h"

// AI 生成部署计划（P1-7）的提示词与解析。**只生成、不执行**：模型返回的
// JSON 必须再经过 DeployPlan::fromJson() 校验，用户还要在部署面板里 review
// → 生成计划 → 二次确认执行。

QString deployAiSystemPrompt();

// 把用户自然语言需求 + 目标机 facts（发行版/包管理器/init/架构）拼成一条
// user message。facts 为空也可以生成，只是模型会保守一些。
QString deployAiUserPrompt(const QString &request, const QString &targetFacts);

struct DeployAiParseResult
{
    bool ok = false;
    DeployPlan plan;
    QString jsonText; // 从回复里抽出来的 JSON（用于编辑/展示）
    QString error;
};

// 容错解析：模型经常包一层 ```json 代码围栏，或者在 JSON 前后加一句
// "这是计划："。先抽 JSON 再交给 DeployPlan 校验；结构不合法一律拒绝。
DeployAiParseResult parseAiDeployPlan(const QString &response);
