#include "core/aitools.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QStringList>

namespace
{
QString shellQuote(const QString &text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('\''), QLatin1String("'\\''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

bool hasControlOrNewline(const QString &text)
{
    for (const QChar &ch : text) {
        if (ch == QLatin1Char('\n') || ch == QLatin1Char('\r') || ch.unicode() < 0x20)
            return true;
    }
    return false;
}

bool isKnownTool(const QString &name)
{
    return name == QLatin1String("read_file") || name == QLatin1String("check_service")
           || name == QLatin1String("run_diagnostic");
}

QString allowedFirstToken(const QString &command)
{
    static const QSet<QString> allowed = {
        QStringLiteral("uptime"),   QStringLiteral("w"),        QStringLiteral("who"),
        QStringLiteral("date"),     QStringLiteral("hostname"), QStringLiteral("uname"),
        QStringLiteral("id"),       QStringLiteral("whoami"),   QStringLiteral("df"),
        QStringLiteral("du"),       QStringLiteral("free"),     QStringLiteral("ps"),
        QStringLiteral("ss"),       QStringLiteral("netstat"),  QStringLiteral("ip"),
        QStringLiteral("systemctl"), QStringLiteral("journalctl"),
        QStringLiteral("cat"),      QStringLiteral("head"),     QStringLiteral("tail"),
        QStringLiteral("grep"),     QStringLiteral("ls"),       QStringLiteral("stat"),
        QStringLiteral("file"),     QStringLiteral("wc"),       QStringLiteral("lsof"),
        QStringLiteral("dmesg"),    QStringLiteral("getent"),   QStringLiteral("nslookup"),
        QStringLiteral("dig"),      QStringLiteral("ping"),     QStringLiteral("traceroute"),
        QStringLiteral("env"),      QStringLiteral("printenv"), QStringLiteral("nproc"),
        QStringLiteral("lscpu"),    QStringLiteral("lsblk"),    QStringLiteral("findmnt"),
        QStringLiteral("mount"),
    };
    return allowed.contains(command) ? command : QString();
}
} // namespace

QString aiToolSystemPrompt()
{
    return QStringLiteral(
        "你可以请求在目标机上执行只读工具来获取真实信息，**不要猜**。需要工具时，"
        "只输出一个 ```tool 代码块（JSON），不要在同一条回复里执行多个工具：\n"
        "```tool\n"
        "{\"tool\":\"read_file\",\"args\":{\"path\":\"/etc/os-release\"},\"reason\":\"确认发行版\"}\n"
        "```\n"
        "可用工具（全部只读）：\n"
        "- read_file {\"path\":\"/绝对路径\"}：读取目标机文本文件，最多 64KB。\n"
        "- check_service {\"name\":\"nginx\"}：查看 systemd 服务的 active/enabled 和 status。\n"
        "- run_diagnostic {\"command\":\"df -h\"}：执行一条只读诊断命令；只允许单条命令，"
        "禁止管道、重定向、命令替换和任何写操作（systemctl restart/stop、apt、rm、"
        "journalctl --vacuum 等会被拒绝）。\n"
        "工具执行前用户会逐条审批；工具结果会以用户消息返回，你再继续回答。"
        "不需要工具时正常回答。不要声称自己已经执行了工具或看到了结果。\n");
}

std::optional<AiToolRequest> parseAiToolRequest(const QString &response, QString *error)
{
    if (error != nullptr)
        error->clear();

    auto parseObject = [&](const QString &candidate) -> std::optional<AiToolRequest> {
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(candidate.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
            return std::nullopt;
        const QJsonObject object = document.object();
        const QString tool = object.value(QStringLiteral("tool")).toString().trimmed();
        if (!isKnownTool(tool))
            return std::nullopt;
        AiToolRequest request;
        request.name = tool;
        request.args = object.value(QStringLiteral("args")).toObject();
        request.reason = object.value(QStringLiteral("reason")).toString();
        return request;
    };

    // 先逐个代码块看，允许模型在工具块前后写说明。
    static const QRegularExpression fence(
        QStringLiteral("```(?:tool|json|JSON)?\\s*\\n?(.*?)```"), QRegularExpression::DotMatchesEverythingOption);
    auto it = fence.globalMatch(response);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (const auto parsed = parseObject(match.captured(1).trimmed()))
            return parsed;
    }

    const int first = response.indexOf(QLatin1Char('{'));
    const int last = response.lastIndexOf(QLatin1Char('}'));
    if (first >= 0 && last > first) {
        if (const auto parsed = parseObject(response.mid(first, last - first + 1)))
            return parsed;
    }
    if (error != nullptr)
        *error = QCoreApplication::translate("AiTools", "没有找到可识别的工具请求。");
    return std::nullopt;
}

bool isReadOnlyDiagnostic(const QString &command)
{
    const QString trimmed = command.trimmed();
    if (trimmed.isEmpty() || hasControlOrNewline(trimmed))
        return false;
    // 单条命令：不允许串联、管道、重定向、命令替换、子 shell、反引号。
    static const QRegularExpression forbidden(QStringLiteral("[;&|><`$(){}\\[\\]\\\\]"));
    if (forbidden.match(trimmed).hasMatch())
        return false;

    const QStringList tokens = trimmed.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (tokens.isEmpty())
        return false;
    QString first = tokens.first();
    if (first.contains(QLatin1Char('/')))
        first = first.section(QLatin1Char('/'), -1);
    if (allowedFirstToken(first).isEmpty())
        return false;

    const QStringList args = tokens.mid(1);
    // 会一直跟读/刷屏的参数：诊断工具不该把 60 秒超时耗在 tail -f 上。
    if (first == QLatin1String("tail") || first == QLatin1String("journalctl")
        || first == QLatin1String("dmesg")) {
        for (const QString &arg : args) {
            if (arg == QLatin1String("-f") || arg == QLatin1String("-F") || arg == QLatin1String("--follow")
                || arg == QLatin1String("-w"))
                return false;
        }
    }
    if (first == QLatin1String("ping")) {
        for (const QString &arg : args) {
            if (arg == QLatin1String("-f") || arg == QLatin1String("--flood"))
                return false;
        }
    }
    auto hasArg = [&](const QString &value) { return args.contains(value); };
    auto firstArg = [&]() { return args.isEmpty() ? QString() : args.first(); };

    if (first == QLatin1String("systemctl")) {
        static const QStringList readOnly = {QStringLiteral("status"), QStringLiteral("show"),
                                             QStringLiteral("is-active"), QStringLiteral("is-enabled"),
                                             QStringLiteral("cat"), QStringLiteral("list-units"),
                                             QStringLiteral("list-unit-files")};
        return readOnly.contains(firstArg());
    }
    if (first == QLatin1String("journalctl")) {
        for (const QString &arg : args) {
            if (arg.startsWith(QLatin1String("--vacuum")) || arg == QLatin1String("--rotate")
                || arg == QLatin1String("--flush") || arg == QLatin1String("--sync")
                || arg == QLatin1String("--setup-keys") || arg == QLatin1String("--update-catalog"))
                return false;
        }
        return true;
    }
    if (first == QLatin1String("ip")) {
        if (args.isEmpty())
            return true;
        if (firstArg() == QLatin1String("-s") || firstArg() == QLatin1String("addr")
            || firstArg() == QLatin1String("a") || firstArg() == QLatin1String("route")
            || firstArg() == QLatin1String("r") || firstArg() == QLatin1String("link")
            || firstArg() == QLatin1String("l")) {
            if (firstArg() == QLatin1String("link") || firstArg() == QLatin1String("l")) {
                // ip link set ... 会改状态；只允许 show/list。
                if (args.size() >= 2 && args.at(1) != QLatin1String("show")
                    && args.at(1) != QLatin1String("list") && args.at(1) != QLatin1String("ls"))
                    return false;
            }
            for (const QString &mutation : {QStringLiteral("add"), QStringLiteral("del"),
                                            QStringLiteral("delete"), QStringLiteral("flush"),
                                            QStringLiteral("change"), QStringLiteral("replace"),
                                            QStringLiteral("set")}) {
                if (hasArg(mutation))
                    return false;
            }
            return true;
        }
        return false;
    }
    if (first == QLatin1String("mount")) {
        if (args.isEmpty())
            return true;
        return args.size() == 1 && args.first() == QLatin1String("-l");
    }
    if (first == QLatin1String("dmesg")) {
        for (const QString &arg : args) {
            if (arg == QLatin1String("-c") || arg == QLatin1String("-C") || arg == QLatin1String("--clear")
                || arg == QLatin1String("--read-clear"))
                return false;
        }
        return true;
    }
    return true;
}

bool aiToolCommand(const AiToolRequest &request, QString *command, QString *error)
{
    if (error != nullptr)
        error->clear();
    if (request.name == QLatin1String("read_file")) {
        const QString path = request.args.value(QStringLiteral("path")).toString().trimmed();
        if (path.isEmpty() || !path.startsWith(QLatin1Char('/')) || path.size() > 1024
            || hasControlOrNewline(path)) {
            if (error != nullptr)
                *error = QCoreApplication::translate("AiTools", "read_file 的 path 必须是绝对路径。");
            return false;
        }
        *command = QStringLiteral("head -c 65536 %1").arg(shellQuote(path));
        return true;
    }
    if (request.name == QLatin1String("check_service")) {
        const QString name = request.args.value(QStringLiteral("name")).toString().trimmed();
        static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_@.:-]+$"));
        if (!valid.match(name).hasMatch()) {
            if (error != nullptr)
                *error = QCoreApplication::translate("AiTools", "check_service 的 name 不合法。");
            return false;
        }
        *command = QStringLiteral("systemctl is-active --quiet %1; echo \"active=$?\"; "
                                  "systemctl is-enabled --quiet %1; echo \"enabled=$?\"; "
                                  "systemctl status --no-pager -l %1 2>&1 | head -n 24")
                       .arg(shellQuote(name));
        return true;
    }
    if (request.name == QLatin1String("run_diagnostic")) {
        const QString diagnostic = request.args.value(QStringLiteral("command")).toString().trimmed();
        if (!isReadOnlyDiagnostic(diagnostic) || diagnostic.size() > 2048) {
            if (error != nullptr)
                *error = QCoreApplication::translate(
                    "AiTools", "诊断命令不在只读白名单内（只允许单条、无管道/重定向/写操作）。");
            return false;
        }
        *command = diagnostic;
        return true;
    }
    if (error != nullptr)
        *error = QCoreApplication::translate("AiTools", "不认识的工具：%1").arg(request.name);
    return false;
}

QString aiToolResultText(const QString &toolName, bool ok, int exitCode, const QString &output)
{
    QString text = QCoreApplication::translate("AiTools", "工具 %1 已执行：%2（退出码 %3）\n")
                       .arg(toolName, ok ? QCoreApplication::translate("AiTools", "完成")
                                         : QCoreApplication::translate("AiTools", "失败"))
                       .arg(exitCode);
    QString body = output;
    if (body.size() > 8000)
        body = body.left(8000) + QCoreApplication::translate("AiTools", "\n…（输出过长，已截断）");
    text += QStringLiteral("```\n") + body + QStringLiteral("\n```");
    return text;
}
