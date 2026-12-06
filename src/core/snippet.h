#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

// 命令片段 / 运行手册的一条。
//
// command 里可以用 `{{变量}}` 或 `{{变量:默认值}}` 占位；插入终端前会先让
// 用户填值，填完渲染成最终命令。**不自动执行**——插入的是输入行，回车由
// 用户自己按。多行片段同理（整段作为一次 bracketed paste 插入，shell 不会
// 把里面的换行当成回车立刻跑）。
struct Snippet
{
    QString id; // QUuid；空 = 还没保存
    QString name;
    QString description;
    QString command;
    QStringList tags;
    qint64 createdAt = 0;
    qint64 updatedAt = 0;

    bool isValid() const { return !name.trimmed().isEmpty() && !command.trimmed().isEmpty(); }
};

// 按出现顺序去重后的变量名。带默认值的变量也算（默认值只是提示框预填）。
QStringList snippetVariables(const QString &command);

// 变量名 → 默认值（只有写了 `{{name:default}}` 的才有）。给变量输入框预填。
QHash<QString, QString> snippetDefaults(const QString &command);

// 用 values 渲染；没有给值就退回默认值，连默认值都没有则保留 `{{name}}`
// 原样——宁可让用户看见漏填的占位符，也不要悄悄渲染成空串去执行一条残缺命令。
QString renderSnippet(const QString &command, const QHash<QString, QString> &values);
