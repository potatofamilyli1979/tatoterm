#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

// 部署计划（P1-6）：一份 JSON 描述"目标机应该是什么样"，引擎负责算出
// 差异（plan）、执行（apply）和尽量撤销（rollback）。P1-7 的 AI 生成计划
// 也输出同一个结构。
//
// 支持四类步骤，都是**幂等**的：执行前先检查当前状态，已经满足就跳过。
struct DeployStep
{
    enum class Type { Package, File, Service, Command };

    Type type = Type::Command;
    QString id;
    QString description;
    // package
    QString packageName;
    // file
    QString path;
    QString content;
    QString mode = QStringLiteral("0644");
    // service
    QString serviceName;
    bool enabled = true; // 同时 enable；false = 只保证在跑，不动 enable 状态
    // command
    QString command;
    QString check; // 退出码 0 = 已经是目标状态；空 = 每次都执行（不幂等）
    QString undo;  // rollback 时执行；空 = 不可回滚

    QJsonObject toJson() const;
};

struct DeployPlan
{
    int version = 1;
    QString name;
    QVector<DeployStep> steps;

    bool isValid(QString *error) const;
    QJsonObject toJson() const;
    static DeployPlan fromJson(const QJsonObject &object, QString *error);
    // 编辑器的起点：一个只碰 /tmp 的示例，不装包、不动服务。
    static DeployPlan sample();
};

QString deployStepTypeName(DeployStep::Type type);
