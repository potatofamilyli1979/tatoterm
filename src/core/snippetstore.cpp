#include "core/snippetstore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace
{
QJsonObject toJson(const Snippet &snippet)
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
    object.insert(QStringLiteral("createdAt"), static_cast<double>(snippet.createdAt));
    object.insert(QStringLiteral("updatedAt"), static_cast<double>(snippet.updatedAt));
    return object;
}

QStringList readTags(const QJsonValue &value)
{
    QStringList tags;
    if (value.isArray()) {
        for (const QJsonValue &entry : value.toArray()) {
            const QString tag = entry.toString().trimmed();
            if (!tag.isEmpty() && !tags.contains(tag))
                tags.append(tag);
        }
    } else if (value.isString()) {
        // 手工改过的文件可能把 tags 写成空格分隔的字符串，接住它。
        for (const QString &tag : value.toString().split(QRegularExpression(QStringLiteral("\\s+")),
                                                         Qt::SkipEmptyParts)) {
            if (!tags.contains(tag))
                tags.append(tag);
        }
    }
    return tags;
}
} // namespace

SnippetStore::SnippetStore(const QString &filePath, QObject *parent)
    : QObject(parent), m_filePath(filePath.isEmpty() ? defaultFilePath() : filePath)
{
    load();
}

QString SnippetStore::defaultFilePath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/.tatoterm");
    return dir + QStringLiteral("/snippets.json");
}

bool SnippetStore::load()
{
    m_snippets.clear();
    QFile file(m_filePath);
    if (!file.exists())
        return true;
    if (!file.open(QIODevice::ReadOnly)) {
        m_lastError = file.errorString();
        return false;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        // 坏文件当空，下一次保存会用一份干净的数据把它覆盖掉。
        m_lastError = tr("片段文件不是合法的 JSON");
        return false;
    }
    const QJsonArray array = document.object().value(QStringLiteral("snippets")).toArray();
    for (const QJsonValue &value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject object = value.toObject();
        Snippet snippet;
        snippet.id = object.value(QStringLiteral("id")).toString().trimmed();
        snippet.name = object.value(QStringLiteral("name")).toString().trimmed();
        snippet.description = object.value(QStringLiteral("description")).toString();
        snippet.command = object.value(QStringLiteral("command")).toString();
        snippet.tags = readTags(object.value(QStringLiteral("tags")));
        snippet.createdAt = static_cast<qint64>(object.value(QStringLiteral("createdAt")).toDouble());
        snippet.updatedAt = static_cast<qint64>(object.value(QStringLiteral("updatedAt")).toDouble());
        // 没有 id 的记录给一个，别让它变成"永远删不掉"的幽灵；名称/命令都空
        // 的记录直接跳过。
        if (snippet.id.isEmpty())
            snippet.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (snippet.name.isEmpty() || snippet.command.trimmed().isEmpty())
            continue;
        if (indexOf(snippet.id) >= 0)
            continue; // 重复 id 只留第一条
        m_snippets.append(snippet);
    }
    return true;
}

bool SnippetStore::save()
{
    const QFileInfo info(m_filePath);
    const QString dir = info.absolutePath();
    if (!dir.isEmpty() && !QDir(dir).exists() && !QDir().mkpath(dir)) {
        m_lastError = tr("建不了片段目录 %1").arg(dir);
        return false;
    }

    QJsonArray array;
    for (const Snippet &snippet : m_snippets)
        array.append(toJson(snippet));
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("snippets"), array);

    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        m_lastError = file.errorString();
        return false;
    }
    if (file.write(QJsonDocument(root).toJson(QJsonDocument::Compact)) < 0) {
        m_lastError = file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        m_lastError = file.errorString();
        return false;
    }
    return true;
}

int SnippetStore::indexOf(const QString &id) const
{
    for (int i = 0; i < m_snippets.size(); ++i) {
        if (m_snippets.at(i).id == id)
            return i;
    }
    return -1;
}

Snippet SnippetStore::snippet(const QString &id) const
{
    const int index = indexOf(id);
    return index >= 0 ? m_snippets.at(index) : Snippet{};
}

QString SnippetStore::add(Snippet snippet)
{
    if (!snippet.isValid()) {
        m_lastError = tr("名称和命令都不能为空");
        return QString();
    }
    if (snippet.id.isEmpty() || indexOf(snippet.id) >= 0)
        snippet.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    snippet.createdAt = now;
    snippet.updatedAt = now;
    m_snippets.append(snippet);
    if (!save()) {
        m_snippets.removeLast();
        return QString();
    }
    emit changed();
    return snippet.id;
}

bool SnippetStore::update(const Snippet &snippet)
{
    if (!snippet.isValid()) {
        m_lastError = tr("名称和命令都不能为空");
        return false;
    }
    const int index = indexOf(snippet.id);
    if (index < 0) {
        m_lastError = tr("片段不存在");
        return false;
    }
    Snippet updated = snippet;
    updated.createdAt = m_snippets.at(index).createdAt;
    updated.updatedAt = QDateTime::currentMSecsSinceEpoch();
    const Snippet previous = m_snippets.at(index);
    m_snippets[index] = updated;
    if (!save()) {
        m_snippets[index] = previous;
        return false;
    }
    emit changed();
    return true;
}

bool SnippetStore::remove(const QString &id)
{
    const int index = indexOf(id);
    if (index < 0)
        return false;
    const Snippet removed = m_snippets.takeAt(index);
    if (!save()) {
        m_snippets.insert(index, removed);
        return false;
    }
    emit changed();
    return true;
}
