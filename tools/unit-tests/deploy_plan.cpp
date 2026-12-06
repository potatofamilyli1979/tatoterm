// 部署计划模型 + plan/apply/rollback 脚本（P1-6）。
//
// 两层验证：
//   1. JSON 模型：合法/非法计划、重复 id、类型/必填字段；
//   2. 真的执行生成的 shell（本机 /bin/sh + 临时目录）：幂等、文件备份/恢复、
//      新建文件删除、命令 undo、失败中止。
// 不测 package/service 的真实安装/启动（需要 root），只检查生成的脚本包含
// 对应命令。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/deploy_plan.cpp /tmp/deploy_plan
//   QT_QPA_PLATFORM=offscreen /tmp/deploy_plan
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <cstdio>

#include "core/deployplan.h"
#include "core/deployscript.h"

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

struct RunResult
{
    QString output;
    int exitCode = -1;
};

RunResult runSh(const QString &script)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), script});
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(1000);
        return {QStringLiteral("timeout"), -1};
    }
    return {QString::fromUtf8(process.readAll()), process.exitCode()};
}

DeployStepOutcome outcomeFor(const QVector<DeployStepOutcome> &outcomes, const QString &id)
{
    for (const DeployStepOutcome &outcome : outcomes) {
        if (outcome.id == id)
            return outcome;
    }
    return {};
}

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("<打不开>");
    return QString::fromUtf8(file.readAll());
}

DeployStep fileStep(const QString &id, const QString &path, const QString &content, const QString &mode = QStringLiteral("0644"))
{
    DeployStep step;
    step.type = DeployStep::Type::File;
    step.id = id;
    step.path = path;
    step.content = content;
    step.mode = mode;
    return step;
}

DeployStep commandStep(const QString &id, const QString &command, const QString &check, const QString &undo)
{
    DeployStep step;
    step.type = DeployStep::Type::Command;
    step.id = id;
    step.command = command;
    step.check = check;
    step.undo = undo;
    return step;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // ── JSON 模型 ──
    {
        const DeployPlan sample = DeployPlan::sample();
        QString error;
        check(sample.isValid(&error), QStringLiteral("示例计划合法"), error);
        const DeployPlan roundtrip = DeployPlan::fromJson(
            QJsonDocument(sample.toJson()).object(), &error);
        check(error.isEmpty() && roundtrip.steps.size() == sample.steps.size()
                  && roundtrip.name == sample.name,
              QStringLiteral("toJson/fromJson 往返"), error);

        QJsonObject bad = sample.toJson();
        bad.remove(QStringLiteral("name"));
        check(!DeployPlan::fromJson(bad, &error).isValid(&error), QStringLiteral("缺 name 被拒绝"), error);

        bad = sample.toJson();
        bad.insert(QStringLiteral("steps"), QJsonArray());
        check(!DeployPlan::fromJson(bad, &error).isValid(&error), QStringLiteral("空 steps 被拒绝"), error);

        DeployPlan duplicate = sample;
        duplicate.steps.append(fileStep(QStringLiteral("demo-file"), QStringLiteral("/tmp/x"), QStringLiteral("x")));
        error.clear();
        check(!duplicate.isValid(&error), QStringLiteral("重复 id 被拒绝"), error);

        DeployPlan badMode = sample;
        badMode.steps[0].mode = QStringLiteral("9999");
        error.clear();
        check(!badMode.isValid(&error), QStringLiteral("非法 mode 被拒绝"), error);

        DeployPlan badType;
        badType.name = QStringLiteral("x");
        DeployStep unknown;
        unknown.id = QStringLiteral("u");
        unknown.type = static_cast<DeployStep::Type>(99);
        badType.steps.append(unknown);
        error.clear();
        check(!badType.isValid(&error), QStringLiteral("未知类型被拒绝"), error);
    }

    // ── 输出协议 ──
    {
        QByteArray backup = QStringLiteral("/tmp/with space/app.conf").toUtf8().toBase64();
        QByteArray detail = QStringLiteral("第一行\n第二行").toUtf8().toBase64();
        const QString output = QStringLiteral(
            "@@TT_STEP a CHANGE %1@@\n"
            "@@TT_FILE a %2 1@@\n"
            "@@TT_SERVICE b 0 0@@\n"
            "@@TT_STEP b FAILED %3@@\n"
            "some command output\n")
                                   .arg(QString::fromLatin1(detail), QString::fromLatin1(backup),
                                        QString::fromLatin1(QByteArrayLiteral("失败").toBase64()));
        const QVector<DeployStepOutcome> outcomes = parseDeployOutput(output);
        check(outcomes.size() == 2, QStringLiteral("解析出两个步骤"), QString::number(outcomes.size()));
        if (outcomes.size() == 2) {
            check(outcomes.at(0).status == QStringLiteral("CHANGE")
                      && outcomes.at(0).detail == QStringLiteral("第一行\n第二行"),
                  QStringLiteral("base64 detail 含换行"));
            check(outcomes.at(0).hasFileState && outcomes.at(0).created
                      && outcomes.at(0).backupPath == QStringLiteral("/tmp/with space/app.conf"),
                  QStringLiteral("文件备份元数据"));
            check(outcomes.at(1).hasServiceState && !outcomes.at(1).wasActive
                      && !outcomes.at(1).wasEnabled,
                  QStringLiteral("服务原状态元数据"));
        }
    }

    // ── 本机执行：apply 幂等 + rollback ──
    {
        QTemporaryDir dir(QStringLiteral("/tmp/tatoterm deploy test-XXXXXX"));
        check(dir.isValid(), QStringLiteral("临时目录（路径带空格）"));
        const QString keep = dir.filePath(QStringLiteral("app dir/keep.conf"));
        const QString created = dir.filePath(QStringLiteral("app dir/created.conf"));
        const QString marker = dir.filePath(QStringLiteral("app dir/marker"));
        QDir().mkpath(dir.filePath(QStringLiteral("app dir")));
        QFile original(keep);
        original.open(QIODevice::WriteOnly);
        original.write("orig\n");
        original.close();

        DeployPlan plan;
        plan.name = QStringLiteral("local test");
        plan.steps = {
            fileStep(QStringLiteral("keep"), keep, QStringLiteral("line1\nit's new\n"), QStringLiteral("0640")),
            fileStep(QStringLiteral("created"), created, QStringLiteral("created\n")),
            commandStep(QStringLiteral("marker"),
                        QStringLiteral("printf done > \"%1\"").arg(marker),
                        QStringLiteral("test -f \"%1\"").arg(marker),
                        QStringLiteral("rm -f \"%1\"").arg(marker)),
        };
        QString error;
        check(plan.isValid(&error), QStringLiteral("本地测试计划合法"), error);

        const RunResult plan1 = runSh(deployPlanScript(plan));
        const QVector<DeployStepOutcome> p1 = parseDeployOutput(plan1.output);
        check(plan1.exitCode == 0 && p1.size() == 3
                  && outcomeFor(p1, QStringLiteral("keep")).status == QStringLiteral("CHANGE")
                  && outcomeFor(p1, QStringLiteral("created")).status == QStringLiteral("CHANGE")
                  && outcomeFor(p1, QStringLiteral("marker")).status == QStringLiteral("CHANGE"),
              QStringLiteral("首次 plan 全是 CHANGE"), plan1.output);

        const RunResult apply1 = runSh(deployApplyScript(plan));
        const QVector<DeployStepOutcome> a1 = parseDeployOutput(apply1.output);
        check(apply1.exitCode == 0
                  && outcomeFor(a1, QStringLiteral("keep")).status == QStringLiteral("CHANGED")
                  && outcomeFor(a1, QStringLiteral("created")).status == QStringLiteral("CHANGED")
                  && outcomeFor(a1, QStringLiteral("marker")).status == QStringLiteral("CHANGED"),
              QStringLiteral("首次 apply 全是 CHANGED"), apply1.output);
        check(readFile(keep) == QStringLiteral("line1\nit's new\n"),
              QStringLiteral("文件内容写入（带引号/换行）"), readFile(keep));
        check(readFile(created) == QStringLiteral("created\n"), QStringLiteral("新文件写入"));
        check(QFile::exists(marker), QStringLiteral("命令已执行"));

        const RunResult apply2 = runSh(deployApplyScript(plan));
        const QVector<DeployStepOutcome> a2 = parseDeployOutput(apply2.output);
        check(apply2.exitCode == 0
                  && outcomeFor(a2, QStringLiteral("keep")).status == QStringLiteral("SKIPPED")
                  && outcomeFor(a2, QStringLiteral("created")).status == QStringLiteral("SKIPPED")
                  && outcomeFor(a2, QStringLiteral("marker")).status == QStringLiteral("SKIPPED"),
              QStringLiteral("第二次 apply 全部 SKIPPED（幂等）"), apply2.output);

        const RunResult plan2 = runSh(deployPlanScript(plan));
        const QVector<DeployStepOutcome> p2 = parseDeployOutput(plan2.output);
        check(outcomeFor(p2, QStringLiteral("keep")).status == QStringLiteral("OK")
                  && outcomeFor(p2, QStringLiteral("created")).status == QStringLiteral("OK")
                  && outcomeFor(p2, QStringLiteral("marker")).status == QStringLiteral("OK"),
              QStringLiteral("再次 plan 全部 OK"), plan2.output);

        QHash<QString, DeployStepOutcome> applied;
        for (const DeployStepOutcome &outcome : a1)
            applied.insert(outcome.id, outcome);
        const RunResult rollback = runSh(deployRollbackScript(plan, applied));
        const QVector<DeployStepOutcome> r = parseDeployOutput(rollback.output);
        check(rollback.exitCode == 0
                  && outcomeFor(r, QStringLiteral("keep")).status == QStringLiteral("RESTORED")
                  && outcomeFor(r, QStringLiteral("created")).status == QStringLiteral("REMOVED")
                  && outcomeFor(r, QStringLiteral("marker")).status == QStringLiteral("RESTORED"),
              QStringLiteral("回滚：恢复/删除/undo"), rollback.output);
        check(readFile(keep) == QStringLiteral("orig\n"), QStringLiteral("原文件内容恢复"), readFile(keep));
        check(!QFile::exists(created), QStringLiteral("新建文件被删除"));
        check(!QFile::exists(marker), QStringLiteral("命令 undo 删除 marker"));

        // 没有 CHANGED 的结果 → rollback 什么都不做。
        const RunResult emptyRollback = runSh(deployRollbackScript(plan, {}));
        check(emptyRollback.exitCode == 0 && parseDeployOutput(emptyRollback.output).isEmpty(),
              QStringLiteral("没有变更时回滚脚本为空转"));
    }

    // ── 失败中止 ──
    {
        QTemporaryDir dir;
        DeployPlan plan;
        plan.name = QStringLiteral("fail test");
        plan.steps = {
            commandStep(QStringLiteral("bad"), QStringLiteral("exit 3"), QString(), QString()),
            fileStep(QStringLiteral("after"), dir.filePath(QStringLiteral("after.txt")), QStringLiteral("x")),
        };
        const RunResult apply = runSh(deployApplyScript(plan));
        const QVector<DeployStepOutcome> outcomes = parseDeployOutput(apply.output);
        check(apply.exitCode != 0, QStringLiteral("失败时脚本退出码非 0"), QString::number(apply.exitCode));
        check(outcomeFor(outcomes, QStringLiteral("bad")).status == QStringLiteral("FAILED"),
              QStringLiteral("失败步骤标 FAILED"));
        check(outcomeFor(outcomes, QStringLiteral("after")).status.isEmpty()
                  && !QFile::exists(dir.filePath(QStringLiteral("after.txt"))),
              QStringLiteral("失败后不再执行后续步骤"));
    }

    // ── package/service 脚本内容（不真执行）──
    {
        DeployPlan plan;
        plan.name = QStringLiteral("system");
        DeployStep pkg;
        pkg.type = DeployStep::Type::Package;
        pkg.id = QStringLiteral("nginx");
        pkg.packageName = QStringLiteral("nginx");
        DeployStep svc;
        svc.type = DeployStep::Type::Service;
        svc.id = QStringLiteral("nginx-service");
        svc.serviceName = QStringLiteral("nginx");
        svc.enabled = true;
        plan.steps = {pkg, svc};
        const QString apply = deployApplyScript(plan);
        check(apply.contains(QStringLiteral("apt-get install")) && apply.contains(QStringLiteral("systemctl start"))
                  && apply.contains(QStringLiteral("systemctl enable")),
              QStringLiteral("package/service 脚本包含安装/启动/启用"));
        const QString rollback = deployRollbackScript(
            plan, {{QStringLiteral("nginx"),
                    [] {
                        DeployStepOutcome o;
                        o.id = QStringLiteral("nginx");
                        o.status = QStringLiteral("CHANGED");
                        return o;
                    }()},
                   {QStringLiteral("nginx-service"),
                    [] {
                        DeployStepOutcome o;
                        o.id = QStringLiteral("nginx-service");
                        o.status = QStringLiteral("CHANGED");
                        o.hasServiceState = true;
                        o.wasActive = false;
                        o.wasEnabled = false;
                        return o;
                    }()}});
        check(rollback.contains(QStringLiteral("apt-get remove"))
                  && rollback.contains(QStringLiteral("systemctl stop"))
                  && rollback.contains(QStringLiteral("systemctl disable")),
              QStringLiteral("package/service 回滚脚本包含卸载/停止/禁用"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
