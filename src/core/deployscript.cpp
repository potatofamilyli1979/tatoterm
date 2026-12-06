#include "core/deployscript.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QRegularExpression>

namespace
{
QString shellQuote(const QString &text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('\''), QLatin1String("'\\''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

QString b64(const QString &text)
{
    return QString::fromLatin1(text.toUtf8().toBase64());
}

QString normalMode(const QString &mode)
{
    QString value = mode;
    while (value.size() > 3 && value.startsWith(QLatin1Char('0')))
        value.remove(0, 1);
    return value;
}

QString contentHash(const QString &content)
{
    return QString::fromLatin1(QCryptographicHash::hash(content.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString functionSuffix(const QString &id)
{
    QString result = id;
    for (QChar &ch : result) {
        if (!ch.isLetterOrNumber())
            ch = QLatin1Char('_');
    }
    return result;
}

QString prelude()
{
    return QStringLiteral(
        "#!/bin/sh\n"
        "LC_ALL=C\n"
        "export LC_ALL\n"
        "tt_b64() { printf '%s' \"$1\" | base64 | tr -d '\\n'; }\n"
        "tt_step() { printf '@@TT_STEP %s %s %s@@\\n' \"$1\" \"$2\" \"$(tt_b64 \"$3\")\"; }\n"
        "tt_file_state() { tt_b=\"$2\"; [ -n \"$tt_b\" ] || tt_b=\"-\"; printf '@@TT_FILE %s %s %s@@\\n' \"$1\" \"$(tt_b64 \"$tt_b\")\" \"$3\"; }\n"
        "tt_service_state() { printf '@@TT_SERVICE %s %s %s@@\\n' \"$1\" \"$2\" \"$3\"; }\n"
        "tt_abort() { printf '@@TT_ABORT %s@@\\n' \"$(tt_b64 \"$1\")\"; }\n"
        "TT_SUDO=\"\"\n"
        "if [ \"$(id -u)\" != 0 ]; then\n"
        "  if command -v sudo >/dev/null 2>&1 && sudo -n true >/dev/null 2>&1; then TT_SUDO=\"sudo -n\"; fi\n"
        "fi\n"
        "tt_fail() { tt_step \"$1\" FAILED \"$2\"; tt_abort \"$2\"; exit 1; }\n"
        "tt_pkg_installed() {\n"
        "  if command -v dpkg >/dev/null 2>&1; then dpkg -s \"$1\" >/dev/null 2>&1; return $?; fi\n"
        "  if command -v rpm >/dev/null 2>&1; then rpm -q \"$1\" >/dev/null 2>&1; return $?; fi\n"
        "  if command -v apk >/dev/null 2>&1; then apk info -e \"$1\" >/dev/null 2>&1; return $?; fi\n"
        "  return 2\n"
        "}\n"
        "tt_pkg_install() {\n"
        "  if command -v apt-get >/dev/null 2>&1; then out=$(DEBIAN_FRONTEND=noninteractive $TT_SUDO apt-get install -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v dnf >/dev/null 2>&1; then out=$($TT_SUDO dnf install -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v yum >/dev/null 2>&1; then out=$($TT_SUDO yum install -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v apk >/dev/null 2>&1; then out=$($TT_SUDO apk add \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v zypper >/dev/null 2>&1; then out=$($TT_SUDO zypper --non-interactive install -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  printf '%s\\n' '没有找到支持的包管理器'; return 1\n"
        "}\n"
        "tt_pkg_remove() {\n"
        "  if command -v apt-get >/dev/null 2>&1; then out=$(DEBIAN_FRONTEND=noninteractive $TT_SUDO apt-get remove -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v dnf >/dev/null 2>&1; then out=$($TT_SUDO dnf remove -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v yum >/dev/null 2>&1; then out=$($TT_SUDO yum remove -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v apk >/dev/null 2>&1; then out=$($TT_SUDO apk del \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  if command -v zypper >/dev/null 2>&1; then out=$($TT_SUDO zypper --non-interactive remove -y \"$1\" 2>&1); rc=$?; printf '%s' \"$out\" | tail -n 4; return $rc; fi\n"
        "  printf '%s\\n' '没有找到支持的包管理器'; return 1\n"
        "}\n"
        "tt_file_ok() {\n"
        "  [ -f \"$1\" ] || return 1\n"
        "  [ \"$(sha256sum \"$1\" 2>/dev/null | cut -d' ' -f1)\" = \"$2\" ] || return 1\n"
        "  [ \"$(stat -c %a \"$1\" 2>/dev/null)\" = \"$3\" ] || return 1\n"
        "  return 0\n"
        "}\n");
}

QString serviceCheckShell(const DeployStep &step, bool forPlan)
{
    const QString id = shellQuote(step.id);
    const QString service = shellQuote(step.serviceName);
    QString code = QStringLiteral("if ! command -v systemctl >/dev/null 2>&1; then\n");
    code += QStringLiteral("  tt_step %1 %2 %3\n")
                .arg(id, forPlan ? QStringLiteral("ERROR") : QStringLiteral("FAILED"),
                     shellQuote(QCoreApplication::translate("DeployScript", "目标机没有 systemctl")))
            + QStringLiteral("else\n");
    code += QStringLiteral("  tt_active=0; systemctl is-active --quiet %1 && tt_active=1\n").arg(service);
    code += QStringLiteral("  tt_enabled=0; systemctl is-enabled --quiet %1 && tt_enabled=1\n").arg(service);
    if (forPlan) {
        code += QStringLiteral("  if [ \"$tt_active\" = 1 ]");
        if (step.enabled)
            code += QStringLiteral(" && [ \"$tt_enabled\" = 1 ]");
        code += QStringLiteral("; then\n    tt_step %1 OK %2\n  else\n    tt_step %1 CHANGE %3\n  fi\n")
                    .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "服务已经是目标状态")),
                         shellQuote(QCoreApplication::translate("DeployScript", "服务未运行或未开机自启")));
    } else {
        code += QStringLiteral("  if [ \"$tt_active\" = 1 ]");
        if (step.enabled)
            code += QStringLiteral(" && [ \"$tt_enabled\" = 1 ]");
        code += QStringLiteral("; then\n    tt_step %1 SKIPPED %2\n  else\n")
                    .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "服务已经是目标状态")));
        code += QStringLiteral("    tt_service_state %1 \"$tt_active\" \"$tt_enabled\"\n").arg(id);
        code += QStringLiteral("    $TT_SUDO systemctl start %1 || tt_fail %2 %3\n")
                    .arg(service, id, shellQuote(QCoreApplication::translate("DeployScript", "启动服务失败（需要 root 或免密 sudo）")));
        if (step.enabled) {
            code += QStringLiteral("    $TT_SUDO systemctl enable %1 || tt_fail %2 %3\n")
                        .arg(service, id, shellQuote(QCoreApplication::translate("DeployScript", "设置开机自启失败（需要 root 或免密 sudo）")));
        }
        code += QStringLiteral("    tt_step %1 CHANGED %2\n  fi\n")
                    .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "服务已按目标启动/启用")));
    }
    code += QStringLiteral("fi\n");
    return code;
}

QString filePlanShell(const DeployStep &step)
{
    return QStringLiteral("if tt_file_ok %1 %2 %3; then\n  tt_step %4 OK %5\nelse\n  tt_step %4 CHANGE %6\nfi\n")
        .arg(shellQuote(step.path), shellQuote(contentHash(step.content)), shellQuote(normalMode(step.mode)),
             shellQuote(step.id), shellQuote(QCoreApplication::translate("DeployScript", "文件与目标一致")),
             shellQuote(QCoreApplication::translate("DeployScript", "文件不存在、内容或权限不一致")));
}

QString fileApplyShell(const DeployStep &step)
{
    const QString id = shellQuote(step.id);
    const QString path = shellQuote(step.path);
    // 备份名带时间戳/PID：不能把 $(date ...) 整个放进单引号里，那样就成
    // 字面量了。拼成 'path'".tatoterm-backup.$(date +%s).$$"。
    const QString backup = shellQuote(step.path) + QStringLiteral("\".tatoterm-backup.$(date +%s).$$\"");
    const QString content = shellQuote(b64(step.content));
    const QString mode = shellQuote(normalMode(step.mode));
    QString code = QStringLiteral("if tt_file_ok %1 %2 %3; then\n  tt_step %4 SKIPPED %5\nelse\n")
                       .arg(path, shellQuote(contentHash(step.content)), mode, id,
                            shellQuote(QCoreApplication::translate("DeployScript", "文件与目标一致")));
    code += QStringLiteral("  mkdir -p \"$(dirname %1)\" 2>/dev/null || { [ -n \"$TT_SUDO\" ] && $TT_SUDO mkdir -p \"$(dirname %1)\"; } || tt_fail %2 %3\n")
                .arg(path, id, shellQuote(QCoreApplication::translate("DeployScript", "创建目录失败（需要 root 或免密 sudo）")));
    code += QStringLiteral("  tt_backup=\"\"; tt_created=0\n");
    code += QStringLiteral("  if [ -e %1 ]; then\n").arg(path);
    code += QStringLiteral("    tt_backup=%1\n").arg(backup);
    code += QStringLiteral("    cp -p %1 \"$tt_backup\" 2>/dev/null || { [ -n \"$TT_SUDO\" ] && $TT_SUDO cp -p %1 \"$tt_backup\"; } || tt_fail %2 %3\n")
                .arg(path, id, shellQuote(QCoreApplication::translate("DeployScript", "备份原文件失败（需要 root 或免密 sudo）")));
    code += QStringLiteral("  else\n    tt_created=1\n  fi\n");
    code += QStringLiteral("  tt_file_state %1 \"$tt_backup\" \"$tt_created\"\n").arg(id);
    code += QStringLiteral("  tt_tmp=$(mktemp \"${TMPDIR:-/tmp}/tatoterm-deploy.XXXXXX\") || tt_fail %1 %2\n")
                .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "创建临时文件失败")));
    code += QStringLiteral("  printf '%s' %1 | base64 -d > \"$tt_tmp\" || { rm -f \"$tt_tmp\"; tt_fail %2 %3; }\n")
                .arg(content, id, shellQuote(QCoreApplication::translate("DeployScript", "解码文件内容失败")));
    code += QStringLiteral("  install -m %1 \"$tt_tmp\" %2 2>/dev/null || { [ -n \"$TT_SUDO\" ] && $TT_SUDO install -m %1 \"$tt_tmp\" %2; } || { rm -f \"$tt_tmp\"; tt_fail %3 %4; }\n")
                .arg(mode, path, id, shellQuote(QCoreApplication::translate("DeployScript", "写入文件失败（需要 root 或免密 sudo）")));
    code += QStringLiteral("  rm -f \"$tt_tmp\"\n");
    code += QStringLiteral("  tt_step %1 CHANGED %2\nfi\n").arg(id, shellQuote(QCoreApplication::translate("DeployScript", "文件已更新")));
    return code;
}

QString packagePlanShell(const DeployStep &step)
{
    return QStringLiteral("if tt_pkg_installed %1; then\n  tt_step %2 OK %3\nelse\n  tt_step %2 CHANGE %4\nfi\n")
        .arg(shellQuote(step.packageName), shellQuote(step.id), shellQuote(QCoreApplication::translate("DeployScript", "已安装")),
             shellQuote(QCoreApplication::translate("DeployScript", "未安装")));
}

QString packageApplyShell(const DeployStep &step)
{
    const QString id = shellQuote(step.id);
    QString code = QStringLiteral("if tt_pkg_installed %1; then\n  tt_step %2 SKIPPED %3\nelse\n")
                       .arg(shellQuote(step.packageName), id, shellQuote(QCoreApplication::translate("DeployScript", "已安装")));
    code += QStringLiteral("  tt_out=$(tt_pkg_install %1); tt_rc=$?\n").arg(shellQuote(step.packageName));
    code += QStringLiteral("  if [ $tt_rc -ne 0 ]; then tt_fail %1 \"安装失败（退出码 $tt_rc）：$tt_out\"; fi\n").arg(id);
    code += QStringLiteral("  tt_step %1 CHANGED %2\nfi\n").arg(id, shellQuote(QCoreApplication::translate("DeployScript", "已安装")));
    return code;
}

QString commandPlanShell(const DeployStep &step)
{
    if (step.check.trimmed().isEmpty()) {
        return QStringLiteral("tt_step %1 CHANGE %2\n")
            .arg(shellQuote(step.id), shellQuote(QCoreApplication::translate("DeployScript", "没有 check，每次执行都会跑")));
    }
    const QString suffix = functionSuffix(step.id);
    QString code = QStringLiteral("tt_cmd_%1_check() {\n%2\n}\n").arg(suffix, step.check);
    code += QStringLiteral("if ( tt_cmd_%1_check ) >/dev/null 2>&1; then\n  tt_step %2 OK %3\nelse\n  tt_step %2 CHANGE %4\nfi\n")
                .arg(suffix, shellQuote(step.id), shellQuote(QCoreApplication::translate("DeployScript", "检查通过")),
                     shellQuote(QCoreApplication::translate("DeployScript", "检查未通过")));
    return code;
}

QString commandApplyShell(const DeployStep &step)
{
    const QString id = shellQuote(step.id);
    const QString suffix = functionSuffix(step.id);
    QString code = QStringLiteral("tt_cmd_%1_run() {\n%2\n}\n").arg(suffix, step.command);
    if (step.check.trimmed().isEmpty()) {
        code += QStringLiteral("if true; then\n");
    } else {
        code += QStringLiteral("tt_cmd_%1_check() {\n%2\n}\n").arg(suffix, step.check);
        code += QStringLiteral("if ( tt_cmd_%1_check ) >/dev/null 2>&1; then\n  tt_step %2 SKIPPED %3\nelse\n")
                    .arg(suffix, id, shellQuote(QCoreApplication::translate("DeployScript", "检查通过，已跳过")));
    }
    code += QStringLiteral("  tt_out=$(tt_cmd_%1_run 2>&1); tt_rc=$?\n").arg(suffix);
    code += QStringLiteral("  if [ $tt_rc -ne 0 ]; then tt_fail %1 \"命令失败（退出码 $tt_rc）：$tt_out\"; fi\n").arg(id);
    code += QStringLiteral("  tt_step %1 CHANGED %2\nfi\n").arg(id, shellQuote(QCoreApplication::translate("DeployScript", "命令已执行")));
    return code;
}

QString stepPlanShell(const DeployStep &step)
{
    switch (step.type) {
    case DeployStep::Type::Package:
        return packagePlanShell(step);
    case DeployStep::Type::File:
        return filePlanShell(step);
    case DeployStep::Type::Service:
        return serviceCheckShell(step, true);
    case DeployStep::Type::Command:
        return commandPlanShell(step);
    }
    return {};
}

QString stepApplyShell(const DeployStep &step)
{
    switch (step.type) {
    case DeployStep::Type::Package:
        return packageApplyShell(step);
    case DeployStep::Type::File:
        return fileApplyShell(step);
    case DeployStep::Type::Service:
        return serviceCheckShell(step, false);
    case DeployStep::Type::Command:
        return commandApplyShell(step);
    }
    return {};
}

QString rollbackStepShell(const DeployStep &step, const DeployStepOutcome &outcome)
{
    const QString id = shellQuote(step.id);
    switch (step.type) {
    case DeployStep::Type::Package: {
        QString code = QStringLiteral("tt_out=$(tt_pkg_remove %1); tt_rc=$?\n").arg(shellQuote(step.packageName));
        code += QStringLiteral("if [ $tt_rc -ne 0 ]; then tt_step %1 FAILED \"卸载失败（退出码 $tt_rc）：$tt_out\"; else tt_step %1 REMOVED %2; fi\n")
                    .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "已卸载（如果它本来就是这次安装的）")));
        return code;
    }
    case DeployStep::Type::File: {
        if (!outcome.hasFileState) {
            return QStringLiteral("tt_step %1 SKIPPED %2\n")
                .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "没有备份信息，跳过")));
        }
        if (outcome.created) {
            return QStringLiteral("if rm -f %1 2>/dev/null || { [ -n \"$TT_SUDO\" ] && $TT_SUDO rm -f %1; }; then\n"
                                  "  tt_step %2 REMOVED %3\n"
                                  "else\n  tt_step %2 FAILED %4; break_rollback=1\nfi\n")
                .arg(shellQuote(step.path), id,
                     shellQuote(QCoreApplication::translate("DeployScript", "已删除这次新建的文件")),
                     shellQuote(QCoreApplication::translate("DeployScript", "删除新文件失败")));
        }
        if (outcome.backupPath.isEmpty()) {
            return QStringLiteral("tt_step %1 SKIPPED %2\n")
                .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "没有备份路径，跳过")));
        }
        return QStringLiteral("if [ -f %1 ]; then\n"
                              "  if cp -p %1 %2 2>/dev/null || { [ -n \"$TT_SUDO\" ] && $TT_SUDO cp -p %1 %2; }; then\n"
                              "    tt_step %3 RESTORED %4\n"
                              "  else\n    tt_step %3 FAILED %5; break_rollback=1\n  fi\n"
                              "else\n  tt_step %3 SKIPPED %6\nfi\n")
            .arg(shellQuote(outcome.backupPath), shellQuote(step.path), id,
                 shellQuote(QCoreApplication::translate("DeployScript", "已从备份恢复")), shellQuote(QCoreApplication::translate("DeployScript", "从备份恢复失败")),
                 shellQuote(QCoreApplication::translate("DeployScript", "备份文件不在了")));
    }
    case DeployStep::Type::Service: {
        if (!outcome.hasServiceState) {
            return QStringLiteral("tt_step %1 SKIPPED %2\n")
                .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "没有服务原状态，跳过")));
        }
        QString code;
        if (!outcome.wasActive) {
            code += QStringLiteral("$TT_SUDO systemctl stop %1 || break_rollback=1\n").arg(shellQuote(step.serviceName));
        }
        if (!outcome.wasEnabled && step.enabled) {
            code += QStringLiteral("$TT_SUDO systemctl disable %1 || break_rollback=1\n").arg(shellQuote(step.serviceName));
        }
        if (code.isEmpty()) {
            return QStringLiteral("tt_step %1 SKIPPED %2\n")
                .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "服务本来就是目标状态")));
        }
        code += QStringLiteral("if [ \"${break_rollback:-0}\" = 1 ]; then tt_step %1 FAILED %2; else tt_step %1 STOPPED %3; fi\n")
                    .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "恢复服务状态失败（需要 root 或免密 sudo）")),
                         shellQuote(QCoreApplication::translate("DeployScript", "已恢复服务状态")));
        return code;
    }
    case DeployStep::Type::Command: {
        if (step.undo.trimmed().isEmpty()) {
            return QStringLiteral("tt_step %1 SKIPPED %2\n")
                .arg(id, shellQuote(QCoreApplication::translate("DeployScript", "没有定义 undo，无法自动回滚")));
        }
        const QString suffix = functionSuffix(step.id);
        QString code = QStringLiteral("tt_cmd_%1_undo() {\n%2\n}\n").arg(suffix, step.undo);
        code += QStringLiteral("if ( tt_cmd_%1_undo ) >/dev/null 2>&1; then tt_step %2 RESTORED %3; else tt_step %2 FAILED %4; break_rollback=1; fi\n")
                    .arg(suffix, id, shellQuote(QCoreApplication::translate("DeployScript", "undo 已执行")),
                         shellQuote(QCoreApplication::translate("DeployScript", "undo 执行失败")));
        return code;
    }
    }
    return {};
}
} // namespace

QString deployPlanScript(const DeployPlan &plan)
{
    QString script = prelude();
    for (const DeployStep &step : plan.steps)
        script += stepPlanShell(step);
    script += QStringLiteral("exit 0\n");
    return script;
}

QString deployApplyScript(const DeployPlan &plan)
{
    QString script = prelude();
    script += QStringLiteral("tt_failed=0\n");
    for (const DeployStep &step : plan.steps)
        script += stepApplyShell(step);
    script += QStringLiteral("exit 0\n");
    return script;
}

QString deployRollbackScript(const DeployPlan &plan, const QHash<QString, DeployStepOutcome> &applyOutcomes)
{
    QString script = prelude();
    script += QStringLiteral("break_rollback=0\ntt_failed=0\n");
    for (int i = plan.steps.size() - 1; i >= 0; --i) {
        const DeployStep &step = plan.steps.at(i);
        const auto it = applyOutcomes.constFind(step.id);
        if (it == applyOutcomes.constEnd() || it->status != QLatin1String("CHANGED"))
            continue;
        script += rollbackStepShell(step, *it);
        script += QStringLiteral("if [ \"${break_rollback:-0}\" = 1 ]; then tt_failed=1; break_rollback=0; fi\n");
    }
    script += QStringLiteral("exit $tt_failed\n");
    return script;
}

QVector<DeployStepOutcome> parseDeployOutput(const QString &output)
{
    QVector<DeployStepOutcome> outcomes;
    QHash<QString, int> indexById;

    auto outcomeFor = [&](const QString &id) -> DeployStepOutcome & {
        const auto it = indexById.constFind(id);
        if (it != indexById.constEnd())
            return outcomes[it.value()];
        DeployStepOutcome outcome;
        outcome.id = id;
        outcomes.append(outcome);
        indexById.insert(id, outcomes.size() - 1);
        return outcomes.last();
    };

    static const QRegularExpression stepPattern(
        QStringLiteral("^@@TT_STEP\\s+(\\S+)\\s+(\\S+)\\s*(\\S*)@@$"));
    static const QRegularExpression filePattern(
        QStringLiteral("^@@TT_FILE\\s+(\\S+)\\s+(\\S+)\\s+(\\S+)@@$"));
    static const QRegularExpression servicePattern(
        QStringLiteral("^@@TT_SERVICE\\s+(\\S+)\\s+(\\S+)\\s+(\\S+)@@$"));

    const QStringList lines = output.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        QRegularExpressionMatch match = stepPattern.match(line);
        if (match.hasMatch()) {
            DeployStepOutcome &outcome = outcomeFor(match.captured(1));
            outcome.status = match.captured(2);
            outcome.detail = QString::fromUtf8(QByteArray::fromBase64(match.captured(3).toLatin1()));
            continue;
        }
        match = filePattern.match(line);
        if (match.hasMatch()) {
            DeployStepOutcome &outcome = outcomeFor(match.captured(1));
            const QString backup = QString::fromUtf8(QByteArray::fromBase64(match.captured(2).toLatin1()));
            outcome.backupPath = backup == QLatin1String("-") ? QString() : backup;
            outcome.created = match.captured(3) == QLatin1String("1");
            outcome.hasFileState = true;
            continue;
        }
        match = servicePattern.match(line);
        if (match.hasMatch()) {
            DeployStepOutcome &outcome = outcomeFor(match.captured(1));
            outcome.wasActive = match.captured(2) == QLatin1String("1");
            outcome.wasEnabled = match.captured(3) == QLatin1String("1");
            outcome.hasServiceState = true;
            continue;
        }
    }
    return outcomes;
}
