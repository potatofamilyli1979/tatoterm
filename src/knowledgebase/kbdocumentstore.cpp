#include "knowledgebase/kbdocumentstore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>
#include <QUuid>

namespace
{
qint64 nowEpochMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

// 正文前 512 字节里第一个非空行，掐掉常见的 markdown 标记符——跟 mdnote
// FileManager::extractSummary() 同样的启发式，不存进 sidecar，扫描时现算。
QString extractSummary(const QString &body)
{
    const QString head = body.left(512);
    for (const QString &lineRaw : head.split(QLatin1Char('\n'))) {
        QString line = lineRaw.trimmed();
        while (!line.isEmpty() &&
               (line.front() == QLatin1Char('#') || line.front() == QLatin1Char('-') ||
                line.front() == QLatin1Char('>') || line.front() == QLatin1Char('*')))
            line = line.mid(1).trimmed();
        if (!line.isEmpty())
            return line;
    }
    return QString();
}
} // namespace

KbDocumentStore::KbDocumentStore(QObject *parent) : QObject(parent) {}

KbDocumentStore::~KbDocumentStore() = default;

bool KbDocumentStore::open(const QString &rootDir)
{
    QString dir = rootDir;
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        if (dir.isEmpty())
            dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + QStringLiteral("/.tatoterm");
        dir += QStringLiteral("/knowledgebase");
    }
    if (!QDir().mkpath(dir))
        return false;
    if (!QDir().mkpath(dir + QStringLiteral("/attachments")))
        return false;
    m_rootDir = dir;

    delete m_watcher;
    m_watcher = new QFileSystemWatcher(this);
    m_watcher->addPath(m_rootDir);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &KbDocumentStore::documentsChanged);
    return true;
}

QString KbDocumentStore::sidecarPath(const QString &id) const
{
    return m_rootDir + QLatin1Char('/') + id + QStringLiteral(".json");
}

QString KbDocumentStore::bodyPath(const QString &id) const
{
    return m_rootDir + QLatin1Char('/') + id + QStringLiteral(".md");
}

QString KbDocumentStore::attachmentsDir() const
{
    return m_rootDir + QStringLiteral("/attachments");
}

bool KbDocumentStore::writeSidecar(const KbDocument &doc) const
{
    QJsonObject o;
    o[QStringLiteral("id")] = doc.id;
    o[QStringLiteral("title")] = doc.title;
    o[QStringLiteral("categoryPath")] = doc.categoryPath;
    o[QStringLiteral("tags")] = QJsonArray::fromStringList(doc.tags);
    o[QStringLiteral("sourceHost")] = doc.sourceHost;
    o[QStringLiteral("createdAt")] = doc.createdAt;
    o[QStringLiteral("updatedAt")] = doc.updatedAt;
    o[QStringLiteral("syncedAt")] = doc.syncedAt;
    o[QStringLiteral("serverId")] = doc.serverId;

    QFile f(sidecarPath(doc.id));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return true;
}

KbDocument KbDocumentStore::readSidecar(const QString &id) const
{
    KbDocument doc;
    doc.id = id;

    QFile f(sidecarPath(id));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        doc.title = o.value(QStringLiteral("title")).toString();
        doc.categoryPath = o.value(QStringLiteral("categoryPath")).toString();
        for (const QJsonValue &v : o.value(QStringLiteral("tags")).toArray())
            doc.tags << v.toString();
        doc.sourceHost = o.value(QStringLiteral("sourceHost")).toString();
        doc.createdAt = o.value(QStringLiteral("createdAt")).toVariant().toLongLong();
        doc.updatedAt = o.value(QStringLiteral("updatedAt")).toVariant().toLongLong();
        doc.syncedAt = o.value(QStringLiteral("syncedAt")).toVariant().toLongLong();
        doc.serverId = o.value(QStringLiteral("serverId")).toString();
    }

    QFile body(bodyPath(id));
    if (body.open(QIODevice::ReadOnly)) {
        doc.sizeBytes = body.size();
        QTextStream stream(&body);
        stream.setEncoding(QStringConverter::Utf8);
        doc.summary = extractSummary(stream.read(512));
    }
    return doc;
}

QVector<KbDocument> KbDocumentStore::listDocuments() const
{
    QVector<KbDocument> docs;
    if (m_rootDir.isEmpty())
        return docs;
    const QDir dir(m_rootDir);
    for (const QFileInfo &info : dir.entryInfoList(QStringList() << QStringLiteral("*.json"), QDir::Files))
        docs << readSidecar(info.completeBaseName());
    return docs;
}

QString KbDocumentStore::createDocument(const QString &title)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    KbDocument doc;
    doc.id = id;
    doc.title = title;
    doc.createdAt = doc.updatedAt = nowEpochMs();
    writeSidecar(doc);

    QFile body(bodyPath(id));
    if (body.open(QIODevice::WriteOnly | QIODevice::Truncate))
        body.close();
    return id;
}

QString KbDocumentStore::loadBody(const QString &id) const
{
    QFile f(bodyPath(id));
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    QTextStream stream(&f);
    stream.setEncoding(QStringConverter::Utf8);
    return stream.readAll();
}

bool KbDocumentStore::saveBody(const QString &id, const QString &markdown)
{
    QFile f(bodyPath(id));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QTextStream stream(&f);
    stream.setEncoding(QStringConverter::Utf8);
    stream << markdown;
    stream.flush();

    KbDocument doc = readSidecar(id);
    doc.updatedAt = nowEpochMs();
    return writeSidecar(doc);
}

bool KbDocumentStore::updateMetadata(const QString &id, const KbDocument &meta)
{
    KbDocument doc = readSidecar(id);
    doc.title = meta.title;
    doc.categoryPath = meta.categoryPath;
    doc.tags = meta.tags;
    doc.sourceHost = meta.sourceHost;
    doc.updatedAt = nowEpochMs();
    return writeSidecar(doc);
}

bool KbDocumentStore::removeDocument(const QString &id)
{
    const bool a = QFile::remove(sidecarPath(id));
    const bool b = QFile::remove(bodyPath(id));
    return a && b;
}
