#include "core/deployai.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>

QString deployAiSystemPrompt()
{
    return QStringLiteral(
        "You are a deployment planner for TatoTerm. Convert the user's request into ONE deployment plan "
        "as a single JSON object. Return JSON only: no markdown fences, no prose, no comments.\n\n"
        "Schema:\n"
        "{\n"
        "  \"version\": 1,\n"
        "  \"name\": \"short human-readable plan name\",\n"
        "  \"steps\": [\n"
        "    {\"id\": \"install-nginx\", \"type\": \"package\", \"name\": \"nginx\", "
        "\"description\": \"optional\"},\n"
        "    {\"id\": \"write-conf\", \"type\": \"file\", \"path\": \"/etc/nginx/conf.d/app.conf\", "
        "\"content\": \"complete file content\", \"mode\": \"0644\", \"description\": \"optional\"},\n"
        "    {\"id\": \"enable-nginx\", \"type\": \"service\", \"name\": \"nginx\", \"enabled\": true, "
        "\"description\": \"optional\"},\n"
        "    {\"id\": \"reload-nginx\", \"type\": \"command\", \"command\": \"nginx -t && systemctl reload nginx\", "
        "\"check\": \"nginx -t\", \"undo\": \"systemctl reload nginx\", \"description\": \"optional\"}\n"
        "  ]\n"
        "}\n\n"
        "Rules:\n"
        "1. Use version 1 exactly. Steps execute in order; rollback runs in reverse.\n"
        "2. Every step needs a unique id containing only letters, digits, underscore, dot, or hyphen.\n"
        "3. A package step installs a package if missing. Use the package name for the target distro "
        "given in the facts.\n"
        "4. A file step writes complete content and sets the mode. Do not use shell variables or "
        "placeholders in content; write the real content.\n"
        "5. A service step ensures the service is running and (when enabled=true) enabled at boot. "
        "Only use it when facts show systemd (or the service manager is systemctl).\n"
        "6. A command step is only for work the declarative steps cannot express. It MUST have a "
        "\"check\" command whose exit code 0 means already done. Add \"undo\" whenever it is possible "
        "and safe. Never use interactive commands, reboot, shutdown, destructive disk operations, or "
        "commands that delete user data. Do not use sudo: the engine handles privileges for "
        "package/service/file steps.\n"
        "7. Keep the plan minimal and idempotent; do not add verification-only commands unless the "
        "user asked for them.\n"
        "8. If the request is ambiguous or unsafe, choose the most conservative plan that satisfies "
        "it; do not invent hosts, credentials, or secrets.\n");
}

QString deployAiUserPrompt(const QString &request, const QString &targetFacts)
{
    QString prompt;
    if (!targetFacts.trimmed().isEmpty()) {
        prompt += QStringLiteral("Target hosts / facts:\n");
        prompt += targetFacts.trimmed();
        prompt += QStringLiteral("\n\n");
    }
    prompt += QStringLiteral("Request:\n");
    prompt += request.trimmed();
    prompt += QStringLiteral("\n\nReturn the deployment plan JSON now.\n");
    return prompt;
}

DeployAiParseResult parseAiDeployPlan(const QString &response)
{
    DeployAiParseResult result;
    const QString trimmed = response.trimmed();
    if (trimmed.isEmpty()) {
        result.error = QCoreApplication::translate("DeployAi", "AI 没有返回内容。");
        return result;
    }

    QString candidate;
    // 优先取第一个 ```json / ``` 围栏；模型偶尔会输出多个代码块，取第一个。
    static const QRegularExpression fence(
        QStringLiteral("```(?:json|JSON)?\\s*\\n?(.*?)```"), QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch fenceMatch = fence.match(trimmed);
    if (fenceMatch.hasMatch()) {
        candidate = fenceMatch.captured(1).trimmed();
    } else {
        const int first = trimmed.indexOf(QLatin1Char('{'));
        const int last = trimmed.lastIndexOf(QLatin1Char('}'));
        if (first >= 0 && last > first)
            candidate = trimmed.mid(first, last - first + 1);
        else
            candidate = trimmed;
    }
    result.jsonText = candidate;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(candidate.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        result.error = QCoreApplication::translate("DeployAi", "AI 返回的不是合法 JSON：%1")
                           .arg(parseError.errorString());
        return result;
    }
    if (!document.isObject()) {
        result.error = QCoreApplication::translate("DeployAi", "AI 返回的 JSON 不是对象。");
        return result;
    }
    QString error;
    const DeployPlan plan = DeployPlan::fromJson(document.object(), &error);
    if (!error.isEmpty()) {
        result.error = QCoreApplication::translate("DeployAi", "计划校验失败：%1").arg(error);
        return result;
    }
    result.ok = true;
    result.plan = plan;
    result.error.clear();
    return result;
}
