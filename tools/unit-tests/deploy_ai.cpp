// AI 生成部署计划（P1-7）的提示词与解析。
//
// 不联网：只测"模型回复 → 严格 DeployPlan"这一段。覆盖：
//   - 纯 JSON / ```json 围栏 / 前后带说明文字；
//   - 非法 JSON、schema 不合法（缺字段/未知类型）一律拒绝；
//   - 提示词里确实带上了 schema 规则、目标 facts 和用户需求。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/deploy_ai.cpp /tmp/deploy_ai
//   QT_QPA_PLATFORM=offscreen /tmp/deploy_ai
#include <QCoreApplication>
#include <QJsonDocument>
#include <cstdio>

#include "core/deployai.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

QString sampleJson()
{
    return QString::fromUtf8(QJsonDocument(DeployPlan::sample().toJson()).toJson(QJsonDocument::Compact));
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // ── 提示词 ──
    {
        const QString system = deployAiSystemPrompt();
        check(system.contains(QStringLiteral("Return JSON only")), QStringLiteral("系统提示要求只输出 JSON"));
        check(system.contains(QStringLiteral("\"version\": 1")) && system.contains(QStringLiteral("\"steps\""))
                  && system.contains(QStringLiteral("package")) && system.contains(QStringLiteral("service")),
              QStringLiteral("系统提示带 schema"));
        check(system.contains(QStringLiteral("check")) && system.contains(QStringLiteral("undo"))
                  && system.contains(QStringLiteral("Do not use sudo")),
              QStringLiteral("系统提示带幂等/回滚/权限约束"));

        const QString user = deployAiUserPrompt(QStringLiteral("装 nginx 并启动"),
                                                QStringLiteral("- web-01: Ubuntu 24.04, apt-get, systemd"));
        check(user.contains(QStringLiteral("装 nginx 并启动"))
                  && user.contains(QStringLiteral("web-01"))
                  && user.contains(QStringLiteral("apt-get")),
              QStringLiteral("用户提示带需求 + facts"), user);
        check(user.contains(QStringLiteral("Return the deployment plan JSON")),
              QStringLiteral("用户提示要求返回计划"));
    }

    // ── 解析：纯 JSON ──
    {
        const DeployAiParseResult result = parseAiDeployPlan(sampleJson());
        check(result.ok && result.plan.steps.size() == 2, QStringLiteral("纯 JSON 解析并校验通过"), result.error);
        check(result.jsonText.startsWith('{'), QStringLiteral("保留下发 JSON 文本"));
    }

    // ── 解析：代码围栏 + 前后说明 ──
    {
        const QString fenced = QStringLiteral("这是计划：\n```json\n%1\n```\n请检查。").arg(sampleJson());
        const DeployAiParseResult result = parseAiDeployPlan(fenced);
        check(result.ok && result.plan.name == DeployPlan::sample().name,
              QStringLiteral("剥离 ```json 围栏"), result.error);

        const QString prose = QStringLiteral("Sure, here it is:\n%1\nLet me know.").arg(sampleJson());
        const DeployAiParseResult result2 = parseAiDeployPlan(prose);
        check(result2.ok, QStringLiteral("前后有说明文字也能抽出 JSON"), result2.error);
    }

    // ── 解析：非法/不合法 ──
    {
        DeployAiParseResult result = parseAiDeployPlan(QString());
        check(!result.ok && !result.error.isEmpty(), QStringLiteral("空回复被拒绝"), result.error);

        result = parseAiDeployPlan(QStringLiteral("```json\n{not json}\n```"));
        check(!result.ok && result.error.contains(QStringLiteral("JSON")),
              QStringLiteral("坏 JSON 被拒绝"), result.error);

        result = parseAiDeployPlan(QStringLiteral("{\"version\":1,\"name\":\"x\",\"steps\":[]}"));
        check(!result.ok && !result.error.isEmpty(), QStringLiteral("空 steps 被拒绝"), result.error);

        result = parseAiDeployPlan(QStringLiteral(
            "{\"version\":1,\"name\":\"x\",\"steps\":[{\"id\":\"a\",\"type\":\"magic\"}]}"));
        check(!result.ok && !result.error.isEmpty(), QStringLiteral("未知 type 被拒绝"), result.error);

        result = parseAiDeployPlan(QStringLiteral(
            "{\"version\":1,\"name\":\"x\",\"steps\":[{\"id\":\"a\",\"type\":\"file\",\"path\":\"/tmp/x\"}]}"));
        check(result.ok, QStringLiteral("合法 file 步骤通过（mode 默认 0644）"), result.error);
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
