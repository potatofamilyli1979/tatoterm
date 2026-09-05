#include "core/truststore.h"

#include <QDateTime>
#include <QDir>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>

namespace
{
QString defaultDbPath()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation) + QStringLiteral("/.tatoterm");
    QDir().mkpath(dir);
    return dir + QStringLiteral("/trust.sqlite3");
}
} // namespace

TrustStore::TrustStore() : m_connectionName(QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

TrustStore::~TrustStore()
{
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connectionName);
}

bool TrustStore::open(const QString &dbPath)
{
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(dbPath.isEmpty() ? defaultDbPath() : dbPath);
    if (!m_db.open()) {
        m_errorString = m_db.lastError().text();
        return false;
    }
    return ensureSchema();
}

bool TrustStore::ensureSchema()
{
    QSqlQuery q(m_db);
    const QStringList statements = {
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS trusted_fingerprints (
                host TEXT NOT NULL,
                port INTEGER NOT NULL,
                protocol TEXT NOT NULL,
                fingerprint TEXT NOT NULL,
                PRIMARY KEY (host, port, protocol)
            )
        )"),
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS fingerprint_audit_log (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                created_at INTEGER NOT NULL,
                host TEXT NOT NULL,
                port INTEGER NOT NULL,
                protocol TEXT NOT NULL,
                old_fingerprint TEXT NOT NULL,
                new_fingerprint TEXT NOT NULL,
                accepted INTEGER NOT NULL
            )
        )"),
    };
    for (const QString &sql : statements) {
        if (!q.exec(sql)) {
            m_errorString = q.lastError().text();
            return false;
        }
    }
    return true;
}

QString TrustStore::findTrustedFingerprint(const QString &host, quint16 port, const QString &protocol) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT fingerprint FROM trusted_fingerprints WHERE host=? AND port=? AND protocol=?"));
    q.addBindValue(host);
    q.addBindValue(port);
    q.addBindValue(protocol);
    if (!q.exec() || !q.next()) {
        m_errorString = q.lastError().text();
        return QString();
    }
    return q.value(0).toString();
}

void TrustStore::trustFingerprint(const QString &host, quint16 port, const QString &protocol,
                                   const QString &fingerprint)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO trusted_fingerprints (host, port, protocol, fingerprint) VALUES (?, ?, ?, ?) "
        "ON CONFLICT(host, port, protocol) DO UPDATE SET fingerprint=excluded.fingerprint"));
    q.addBindValue(host);
    q.addBindValue(port);
    q.addBindValue(protocol);
    q.addBindValue(fingerprint);
    if (!q.exec())
        m_errorString = q.lastError().text();
}

void TrustStore::logFingerprintDecision(const QString &host, quint16 port, const QString &protocol,
                                         const QString &oldFingerprint, const QString &newFingerprint,
                                         bool accepted)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO fingerprint_audit_log "
                             "(created_at, host, port, protocol, old_fingerprint, new_fingerprint, accepted) "
                             "VALUES (?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(host);
    q.addBindValue(port);
    q.addBindValue(protocol);
    q.addBindValue(oldFingerprint);
    q.addBindValue(newFingerprint);
    q.addBindValue(accepted ? 1 : 0);
    if (!q.exec())
        m_errorString = q.lastError().text();
}
