#include "core/teamsnippet.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace teamsnippet
{
QString markerTag()
{
    return QStringLiteral("tatoterm-snippet");
}

QString bodyFor(const Snippet &snippet)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), snippet.id);
    object.insert(QStringLiteral("name"), snippet.name);
    object.insert(QStringLiteral("description"), snippet.description);
    object.insert(QStringLiteral("command"), snippet.command);
    QJsonArray tags;
    for (const QString &tag : snippet.tags)
        tags.append(tag);
    object.insert(QStringLiteral("tags"), tags);

    QString body;
    if (!snippet.description.isEmpty())
        body += snippet.description + QStringLiteral("\n\n");
    body += QStringLiteral("```snippet\n");
    body += QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented));
    body += QStringLiteral("```\n");
    return body;
}

bool parseBody(const QString &body, const QString &fallbackTitle, const QStringList &fallbackTags,
               Snippet *snippet, QString *error)
{
    if (error != nullptr)
        error->clear();
    static const QRegularExpression fence(
        QStringLiteral("```snippet\\s*\\n(.*?)```"), QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch match = fence.match(body);
    if (!match.hasMatch()) {
        if (error != nullptr)
            *error = QCoreApplication::translate("TeamSnippet", "正文里没有 ```snippet JSON 块。");
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(match.captured(1).trimmed().toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error != nullptr)
            *error = QCoreApplication::translate("TeamSnippet", "snippet JSON 解析失败：%1")
                         .arg(parseError.errorString());
        return false;
    }
    const QJsonObject object = document.object();
    Snippet parsed;
    parsed.id = object.value(QStringLiteral("id")).toString();
    parsed.name = object.value(QStringLiteral("name")).toString().trimmed();
    if (parsed.name.isEmpty())
        parsed.name = fallbackTitle.trimmed();
    parsed.description = object.value(QStringLiteral("description")).toString();
    parsed.command = object.value(QStringLiteral("command")).toString();
    const QJsonArray tags = object.value(QStringLiteral("tags")).toArray();
    for (const QJsonValue &tag : tags) {
        const QString text = tag.toString().trimmed();
        if (!text.isEmpty() && text != markerTag() && !parsed.tags.contains(text))
            parsed.tags.append(text);
    }
    if (parsed.tags.isEmpty()) {
        for (const QString &tag : fallbackTags) {
            if (!tag.isEmpty() && tag != markerTag() && !parsed.tags.contains(tag))
                parsed.tags.append(tag);
        }
    }
    if (parsed.name.isEmpty() || parsed.command.trimmed().isEmpty()) {
        if (error != nullptr)
            *error = QCoreApplication::translate("TeamSnippet", "片段名称或命令为空。");
        return false;
    }
    *snippet = parsed;
    return true;
}
} // namespace teamsnippet
