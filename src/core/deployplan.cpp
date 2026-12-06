#include "core/deployplan.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

namespace
{
bool parseStep(const QJsonObject &object, int index, DeployStep *step, QString *error)
{
    const QString type = object.value(QStringLiteral("type")).toString().trimmed();
    if (type == QLatin1String("package")) {
        step->type = DeployStep::Type::Package;
        step->packageName = object.value(QStringLiteral("name")).toString().trimmed();
        if (step->packageName.isEmpty()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步（package）缺少 name。").arg(index + 1);
            return false;
        }
    } else if (type == QLatin1String("file")) {
        step->type = DeployStep::Type::File;
        step->path = object.value(QStringLiteral("path")).toString().trimmed();
        step->content = object.value(QStringLiteral("content")).toString();
        step->mode = object.value(QStringLiteral("mode")).toString(QStringLiteral("0644")).trimmed();
        if (step->path.isEmpty()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步（file）缺少 path。").arg(index + 1);
            return false;
        }
        static const QRegularExpression modePattern(QStringLiteral("^0?[0-7]{3}$"));
        if (!modePattern.match(step->mode).hasMatch()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步（file）的 mode 必须是 0644 这样的三位/四位八进制。").arg(index + 1);
            return false;
        }
    } else if (type == QLatin1String("service")) {
        step->type = DeployStep::Type::Service;
        step->serviceName = object.value(QStringLiteral("name")).toString().trimmed();
        step->enabled = object.value(QStringLiteral("enabled")).toBool(true);
        if (step->serviceName.isEmpty()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步（service）缺少 name。").arg(index + 1);
            return false;
        }
    } else if (type == QLatin1String("command")) {
        step->type = DeployStep::Type::Command;
        step->command = object.value(QStringLiteral("command")).toString();
        step->check = object.value(QStringLiteral("check")).toString();
        step->undo = object.value(QStringLiteral("undo")).toString();
        if (step->command.trimmed().isEmpty()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步（command）缺少 command。").arg(index + 1);
            return false;
        }
    } else {
        *error = QCoreApplication::translate("DeployPlan", "第 %1 步的 type 不认识：%2（只支持 package / file / service / command）。")
                     .arg(index + 1)
                     .arg(type.isEmpty() ? QStringLiteral("（空）") : type);
        return false;
    }
    return true;
}
} // namespace

QString deployStepTypeName(DeployStep::Type type)
{
    switch (type) {
    case DeployStep::Type::Package:
        return QStringLiteral("package");
    case DeployStep::Type::File:
        return QStringLiteral("file");
    case DeployStep::Type::Service:
        return QStringLiteral("service");
    case DeployStep::Type::Command:
        return QStringLiteral("command");
    }
    return {};
}

QJsonObject DeployStep::toJson() const
{
    QJsonObject object;
    object.insert(QStringLiteral("type"), deployStepTypeName(type));
    if (!id.isEmpty())
        object.insert(QStringLiteral("id"), id);
    if (!description.isEmpty())
        object.insert(QStringLiteral("description"), description);
    switch (type) {
    case Type::Package:
        object.insert(QStringLiteral("name"), packageName);
        break;
    case Type::File:
        object.insert(QStringLiteral("path"), path);
        object.insert(QStringLiteral("content"), content);
        object.insert(QStringLiteral("mode"), mode);
        break;
    case Type::Service:
        object.insert(QStringLiteral("name"), serviceName);
        object.insert(QStringLiteral("enabled"), enabled);
        break;
    case Type::Command:
        object.insert(QStringLiteral("command"), command);
        if (!check.isEmpty())
            object.insert(QStringLiteral("check"), check);
        if (!undo.isEmpty())
            object.insert(QStringLiteral("undo"), undo);
        break;
    }
    return object;
}

QJsonObject DeployPlan::toJson() const
{
    QJsonObject object;
    object.insert(QStringLiteral("version"), version);
    object.insert(QStringLiteral("name"), name);
    QJsonArray array;
    for (const DeployStep &step : steps)
        array.append(step.toJson());
    object.insert(QStringLiteral("steps"), array);
    return object;
}

DeployPlan DeployPlan::fromJson(const QJsonObject &object, QString *error)
{
    DeployPlan plan;
    plan.version = object.value(QStringLiteral("version")).toInt(1);
    plan.name = object.value(QStringLiteral("name")).toString().trimmed();
    if (plan.version != 1) {
        *error = QCoreApplication::translate("DeployPlan", "不支持的部署计划版本 %1（当前只支持 1）。").arg(plan.version);
        return {};
    }
    if (plan.name.isEmpty()) {
        *error = QCoreApplication::translate("DeployPlan", "部署计划缺少 name。");
        return {};
    }
    const QJsonValue stepsValue = object.value(QStringLiteral("steps"));
    if (!stepsValue.isArray() || stepsValue.toArray().isEmpty()) {
        *error = QCoreApplication::translate("DeployPlan", "部署计划至少要有一个 steps。");
        return {};
    }
    QSet<QString> ids;
    const QJsonArray array = stepsValue.toArray();
    for (int i = 0; i < array.size(); ++i) {
        if (!array.at(i).isObject()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步不是 JSON 对象。").arg(i + 1);
            return {};
        }
        DeployStep step;
        if (!parseStep(array.at(i).toObject(), i, &step, error))
            return {};
        step.id = array.at(i).toObject().value(QStringLiteral("id")).toString().trimmed();
        step.description = array.at(i).toObject().value(QStringLiteral("description")).toString();
        if (step.id.isEmpty())
            step.id = QStringLiteral("step-%1").arg(i + 1);
        static const QRegularExpression idPattern(QStringLiteral("^[A-Za-z0-9_.-]+$"));
        if (!idPattern.match(step.id).hasMatch()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步的 id 只能用字母、数字、下划线、点和短横线：%2").arg(i + 1).arg(step.id);
            return {};
        }
        if (ids.contains(step.id)) {
            *error = QCoreApplication::translate("DeployPlan", "步骤 id 重复：%1").arg(step.id);
            return {};
        }
        ids.insert(step.id);
        plan.steps.append(step);
    }
    if (!plan.isValid(error))
        return {};
    return plan;
}

bool DeployPlan::isValid(QString *error) const
{
    if (version != 1) {
        *error = QCoreApplication::translate("DeployPlan", "不支持的部署计划版本 %1。").arg(version);
        return false;
    }
    if (name.trimmed().isEmpty()) {
        *error = QCoreApplication::translate("DeployPlan", "部署计划缺少 name。");
        return false;
    }
    if (steps.isEmpty()) {
        *error = QCoreApplication::translate("DeployPlan", "部署计划没有步骤。");
        return false;
    }
    QSet<QString> ids;
    static const QRegularExpression idPattern(QStringLiteral("^[A-Za-z0-9_.-]+$"));
    static const QRegularExpression modePattern(QStringLiteral("^0?[0-7]{3}$"));
    for (int i = 0; i < steps.size(); ++i) {
        const DeployStep &step = steps.at(i);
        if (!idPattern.match(step.id).hasMatch()) {
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步的 id 不合法：%2").arg(i + 1).arg(step.id);
            return false;
        }
        if (ids.contains(step.id)) {
            *error = QCoreApplication::translate("DeployPlan", "步骤 id 重复：%1").arg(step.id);
            return false;
        }
        ids.insert(step.id);
        switch (step.type) {
        case DeployStep::Type::Package:
            if (step.packageName.trimmed().isEmpty()) {
                *error = QCoreApplication::translate("DeployPlan", "第 %1 步（package）缺少 name。").arg(i + 1);
                return false;
            }
            break;
        case DeployStep::Type::File:
            if (step.path.trimmed().isEmpty()) {
                *error = QCoreApplication::translate("DeployPlan", "第 %1 步（file）缺少 path。").arg(i + 1);
                return false;
            }
            if (!modePattern.match(step.mode).hasMatch()) {
                *error = QCoreApplication::translate("DeployPlan", "第 %1 步（file）的 mode 不合法：%2").arg(i + 1).arg(step.mode);
                return false;
            }
            break;
        case DeployStep::Type::Service:
            if (step.serviceName.trimmed().isEmpty()) {
                *error = QCoreApplication::translate("DeployPlan", "第 %1 步（service）缺少 name。").arg(i + 1);
                return false;
            }
            break;
        case DeployStep::Type::Command:
            if (step.command.trimmed().isEmpty()) {
                *error = QCoreApplication::translate("DeployPlan", "第 %1 步（command）缺少 command。").arg(i + 1);
                return false;
            }
            break;
        default:
            *error = QCoreApplication::translate("DeployPlan", "第 %1 步的 type 不合法。").arg(i + 1);
            return false;
        }
    }
    return true;
}

DeployPlan DeployPlan::sample()
{
    DeployPlan plan;
    plan.name = QCoreApplication::translate("DeployPlan", "示例：写一个文件");
    DeployStep file;
    file.type = DeployStep::Type::File;
    file.id = QStringLiteral("demo-file");
    file.description = QCoreApplication::translate("DeployPlan", "写 /tmp/tatoterm-deploy-demo.txt");
    file.path = QStringLiteral("/tmp/tatoterm-deploy-demo.txt");
    file.content = QStringLiteral("hello from TatoTerm\n");
    file.mode = QStringLiteral("0644");
    plan.steps.append(file);

    DeployStep command;
    command.type = DeployStep::Type::Command;
    command.id = QStringLiteral("demo-check");
    command.description = QCoreApplication::translate("DeployPlan", "文件在就跳过，回滚时删掉");
    command.command = QStringLiteral("echo deployment demo ok");
    command.check = QStringLiteral("test -f /tmp/tatoterm-deploy-demo.txt");
    command.undo = QStringLiteral("rm -f /tmp/tatoterm-deploy-demo.txt");
    plan.steps.append(command);
    return plan;
}
