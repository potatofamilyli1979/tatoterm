#include "core/snippet.h"

#include <QRegularExpression>

namespace
{
// `{{name}}` / `{{name:default}}`。变量名限制成常见标识符字符，避免把
// shell 的 `{{...}}` 花括号语法（awk/模板）误当成占位符。
const QRegularExpression &placeholderPattern()
{
    static const QRegularExpression pattern(
        QStringLiteral(R"(\{\{\s*([A-Za-z0-9_.-]+)\s*(?::([^}]*))?\s*\}\})"));
    return pattern;
}
} // namespace

QStringList snippetVariables(const QString &command)
{
    QStringList variables;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(command);
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        if (!variables.contains(name))
            variables.append(name);
    }
    return variables;
}

QHash<QString, QString> snippetDefaults(const QString &command)
{
    QHash<QString, QString> defaults;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(command);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (!match.captured(2).isNull() && !defaults.contains(match.captured(1)))
            defaults.insert(match.captured(1), match.captured(2));
    }
    return defaults;
}

QString renderSnippet(const QString &command, const QHash<QString, QString> &values)
{
    if (command.isEmpty())
        return command;
    const QHash<QString, QString> defaults = snippetDefaults(command);
    QString rendered;
    rendered.reserve(command.size());
    int last = 0;
    QRegularExpressionMatchIterator it = placeholderPattern().globalMatch(command);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        rendered += command.mid(last, match.capturedStart() - last);
        const QString name = match.captured(1);
        if (values.contains(name))
            rendered += values.value(name);
        else if (defaults.contains(name))
            rendered += defaults.value(name);
        else
            rendered += match.captured(0); // 保留原样，提醒还漏填
        last = match.capturedEnd();
    }
    rendered += command.mid(last);
    return rendered;
}
