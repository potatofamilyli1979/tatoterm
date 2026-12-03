#include "core/profilestore.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QPair>
#include <QSet>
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
    return dir + QStringLiteral("/profiles.sqlite3");
}

qint64 nowEpoch()
{
    return QDateTime::currentSecsSinceEpoch();
}

// groups/tags/connections 的 updated_at 专用——账号同步(Phase 6b)的
// last-write-wins 判定要用这一份，秒级精度在自动化场景(比如短时间内连续
// 两次同步)下会撞到同一秒，跟服务端(Django auto_now，微秒精度)比较时
// 出现"本地明明更晚，却因为截断成同一秒而判负"的问题。createdAt/
// lastConnectedAt 只是展示用，不参与 LWW 比较，继续用秒级的 nowEpoch()。
qint64 nowEpochMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}
} // namespace

ProfileStore::ProfileStore() : m_connectionName(QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

ProfileStore::~ProfileStore()
{
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connectionName);
}

bool ProfileStore::open(const QString &dbPath)
{
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(dbPath.isEmpty() ? defaultDbPath() : dbPath);
    if (!m_db.open()) {
        m_errorString = m_db.lastError().text();
        return false;
    }
    QSqlQuery pragma(m_db);
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    return ensureSchema();
}

bool ProfileStore::ensureSchema()
{
    QSqlQuery q(m_db);
    const QStringList statements = {
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS groups (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                parent_id INTEGER REFERENCES groups(id) ON DELETE CASCADE,
                name TEXT NOT NULL
            )
        )"),
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS tags (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                name TEXT NOT NULL UNIQUE
            )
        )"),
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS connections (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                name TEXT NOT NULL,
                protocol TEXT NOT NULL,
                host TEXT,
                port INTEGER,
                username TEXT,
                auth_method TEXT,
                private_key_path TEXT,
                credential_ref TEXT,
                jump_host_id INTEGER REFERENCES connections(id) ON DELETE SET NULL,
                group_id INTEGER REFERENCES groups(id) ON DELETE SET NULL,
                favorite INTEGER NOT NULL DEFAULT 0,
                login_command TEXT,
                terminal_color_scheme TEXT,
                protocol_options TEXT,
                created_at INTEGER,
                updated_at INTEGER,
                last_connected_at INTEGER
            )
        )"),
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS connection_tags (
                connection_id INTEGER NOT NULL REFERENCES connections(id) ON DELETE CASCADE,
                tag_id INTEGER NOT NULL REFERENCES tags(id) ON DELETE CASCADE,
                PRIMARY KEY (connection_id, tag_id)
            )
        )"),
        // 账号同步(Phase 6b)——本地删除一条已经同步过的记录(server_id 非空)
        // 时先在这里补一条墓碑，push 时读出来告诉服务端"这条要删"，服务端
        // 确认后再清掉。本地这边是真删行(不是软删)，不需要 groups/tags/
        // connections 各自再带一个 deleted_at 列。
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS sync_tombstones (
                entity_type TEXT NOT NULL,
                server_id TEXT NOT NULL,
                deleted_at INTEGER NOT NULL
            )
        )"),
        // 目标系统的探测缓存——连接成功后由 SshWorker 的只读探测脚本产出，
        // 只在本机使用，不参与账号同步（理由见 profilestore.h 里 saveHostFacts
        // 上面那段）。连接删掉时跟着级联删除（foreign_keys 已在 open() 里打开）。
        // 远程桌面协议握手里能拿到的远端标识（证书 CN / desktop name /
        // 分辨率 / agent 状态）——跟 host_facts 一样是纯本机缓存。
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS remote_identity (
                connection_id INTEGER PRIMARY KEY REFERENCES connections(id) ON DELETE CASCADE,
                protocol TEXT NOT NULL,
                desktop_name TEXT,
                cert_common_name TEXT,
                width INTEGER NOT NULL DEFAULT 0,
                height INTEGER NOT NULL DEFAULT 0,
                agent_connected INTEGER NOT NULL DEFAULT 0,
                agent_known INTEGER NOT NULL DEFAULT 0,
                observed_at INTEGER NOT NULL DEFAULT 0
            )
        )"),
        QStringLiteral(R"(
            CREATE TABLE IF NOT EXISTS host_facts (
                connection_id INTEGER PRIMARY KEY REFERENCES connections(id) ON DELETE CASCADE,
                os_id TEXT,
                os_name TEXT,
                pretty_name TEXT,
                version TEXT,
                codename TEXT,
                family TEXT,
                sys_name TEXT,
                kernel TEXT,
                arch TEXT,
                init TEXT,
                package_manager TEXT,
                has_sudo INTEGER NOT NULL DEFAULT 0,
                is_container INTEGER NOT NULL DEFAULT 0,
                detected_at INTEGER NOT NULL DEFAULT 0
            )
        )"),
    };
    for (const QString &sql : statements) {
        if (!q.exec(sql)) {
            m_errorString = q.lastError().text();
            return false;
        }
    }

    // 账号同步(Phase 6b)给已有表补列——SQLite 的 ALTER TABLE ADD COLUMN 重复
    // 执行会报错(不像 CREATE TABLE IF NOT EXISTS 天然幂等)，先查一下列存不存在。
    const QVector<QPair<QString, QString>> newColumns = {
        {QStringLiteral("connections"), QStringLiteral("server_id TEXT")},
        {QStringLiteral("groups"), QStringLiteral("updated_at INTEGER")},
        {QStringLiteral("groups"), QStringLiteral("server_id TEXT")},
        {QStringLiteral("tags"), QStringLiteral("updated_at INTEGER")},
        {QStringLiteral("tags"), QStringLiteral("server_id TEXT")},
    };
    for (const auto &entry : newColumns) {
        const QString columnName = entry.second.section(QLatin1Char(' '), 0, 0);
        if (columnExists(entry.first, columnName))
            continue;
        if (!q.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2").arg(entry.first, entry.second))) {
            m_errorString = q.lastError().text();
            return false;
        }
    }
    return true;
}

bool ProfileStore::columnExists(const QString &table, const QString &column) const
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table)))
        return false;
    while (q.next()) {
        if (q.value(QStringLiteral("name")).toString().compare(column, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

namespace
{
ConnectionProfile profileFromQuery(const QSqlQuery &q)
{
    ConnectionProfile p;
    p.id = q.value(QStringLiteral("id")).toLongLong();
    p.name = q.value(QStringLiteral("name")).toString();
    p.protocol = connectionProtocolFromCode(q.value(QStringLiteral("protocol")).toString());
    p.host = q.value(QStringLiteral("host")).toString();
    p.port = static_cast<quint16>(q.value(QStringLiteral("port")).toUInt());
    p.username = q.value(QStringLiteral("username")).toString();
    p.authMethod = sshAuthMethodFromCode(q.value(QStringLiteral("auth_method")).toString());
    p.privateKeyPath = q.value(QStringLiteral("private_key_path")).toString();
    p.credentialRef = q.value(QStringLiteral("credential_ref")).toString();
    p.jumpHostId = q.value(QStringLiteral("jump_host_id")).toLongLong();
    p.groupId = q.value(QStringLiteral("group_id")).toLongLong();
    p.favorite = q.value(QStringLiteral("favorite")).toInt() != 0;
    p.loginCommand = q.value(QStringLiteral("login_command")).toString();
    p.terminalColorScheme = q.value(QStringLiteral("terminal_color_scheme")).toString();
    const QByteArray optionsJson = q.value(QStringLiteral("protocol_options")).toByteArray();
    if (!optionsJson.isEmpty())
        p.protocolOptions = QJsonDocument::fromJson(optionsJson).object();
    p.createdAt = q.value(QStringLiteral("created_at")).toLongLong();
    p.updatedAt = q.value(QStringLiteral("updated_at")).toLongLong();
    p.lastConnectedAt = q.value(QStringLiteral("last_connected_at")).toLongLong();
    p.serverId = q.value(QStringLiteral("server_id")).toString();
    return p;
}

const char *kProfileColumns =
    "id, name, protocol, host, port, username, auth_method, private_key_path, credential_ref, "
    "jump_host_id, group_id, favorite, login_command, terminal_color_scheme, protocol_options, "
    "created_at, updated_at, last_connected_at, server_id";
} // namespace

void ProfileStore::loadProfileTags(ConnectionProfile &profile) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT t.name FROM tags t "
                             "JOIN connection_tags ct ON ct.tag_id = t.id "
                             "WHERE ct.connection_id = ? ORDER BY t.name"));
    q.addBindValue(profile.id);
    if (!q.exec())
        return;
    QStringList tags;
    while (q.next())
        tags << q.value(0).toString();
    profile.tags = tags;
}

QVector<ConnectionProfile> ProfileStore::listProfiles() const
{
    QVector<ConnectionProfile> result;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT %1 FROM connections ORDER BY name COLLATE NOCASE").arg(kProfileColumns)))
        return result;
    while (q.next()) {
        ConnectionProfile p = profileFromQuery(q);
        loadProfileTags(p);
        result << p;
    }
    return result;
}

std::optional<ConnectionProfile> ProfileStore::findProfile(qint64 id) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT %1 FROM connections WHERE id = ?").arg(kProfileColumns));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return std::nullopt;
    ConnectionProfile p = profileFromQuery(q);
    loadProfileTags(p);
    return p;
}

qint64 ProfileStore::ensureTagId(const QString &tagName)
{
    QSqlQuery select(m_db);
    select.prepare(QStringLiteral("SELECT id FROM tags WHERE name = ?"));
    select.addBindValue(tagName);
    if (select.exec() && select.next())
        return select.value(0).toLongLong();

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral("INSERT INTO tags (name, updated_at) VALUES (?, ?)"));
    insert.addBindValue(tagName);
    insert.addBindValue(nowEpochMs());
    if (!insert.exec())
        return 0;
    return insert.lastInsertId().toLongLong();
}

void ProfileStore::saveProfileTags(qint64 profileId, const QStringList &tags)
{
    QSqlQuery clear(m_db);
    clear.prepare(QStringLiteral("DELETE FROM connection_tags WHERE connection_id = ?"));
    clear.addBindValue(profileId);
    clear.exec();

    for (const QString &tag : tags) {
        const QString trimmed = tag.trimmed();
        if (trimmed.isEmpty())
            continue;
        const qint64 tagId = ensureTagId(trimmed);
        if (tagId == 0)
            continue;
        QSqlQuery link(m_db);
        link.prepare(
            QStringLiteral("INSERT OR IGNORE INTO connection_tags (connection_id, tag_id) VALUES (?, ?)"));
        link.addBindValue(profileId);
        link.addBindValue(tagId);
        link.exec();
    }
}

qint64 ProfileStore::addProfile(ConnectionProfile profile)
{
    const qint64 now = nowEpochMs();
    profile.createdAt = now;
    profile.updatedAt = now;

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO connections (name, protocol, host, port, username, auth_method, private_key_path, "
        "credential_ref, jump_host_id, group_id, favorite, login_command, terminal_color_scheme, "
        "protocol_options, created_at, updated_at, last_connected_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(profile.name);
    q.addBindValue(connectionProtocolCode(profile.protocol));
    q.addBindValue(profile.host);
    q.addBindValue(profile.port);
    q.addBindValue(profile.username);
    q.addBindValue(sshAuthMethodCode(profile.authMethod));
    q.addBindValue(profile.privateKeyPath);
    q.addBindValue(profile.credentialRef);
    q.addBindValue(profile.jumpHostId == 0 ? QVariant() : QVariant(profile.jumpHostId));
    q.addBindValue(profile.groupId == 0 ? QVariant() : QVariant(profile.groupId));
    q.addBindValue(profile.favorite ? 1 : 0);
    q.addBindValue(profile.loginCommand);
    q.addBindValue(profile.terminalColorScheme);
    q.addBindValue(QString::fromUtf8(QJsonDocument(profile.protocolOptions).toJson(QJsonDocument::Compact)));
    q.addBindValue(profile.createdAt);
    q.addBindValue(profile.updatedAt);
    q.addBindValue(profile.lastConnectedAt);

    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return 0;
    }
    const qint64 id = q.lastInsertId().toLongLong();
    saveProfileTags(id, profile.tags);
    return id;
}

bool ProfileStore::updateProfile(const ConnectionProfile &profile)
{
    if (profile.id == 0)
        return false;

    // 换了目标主机之后，缓存的系统信息属于上一台机器，必须丢掉；只改名字/
    // 分组/标签时保留，否则用户改个名列表图标就没了。必须在 UPDATE 之前判断
    // ——targetChanged() 读的是数据库里还没被覆盖的旧值。
    if (targetChanged(profile.id, profile.host, profile.port, profile.username))
        dropObservations(profile.id);

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "UPDATE connections SET name=?, protocol=?, host=?, port=?, username=?, auth_method=?, "
        "private_key_path=?, credential_ref=?, jump_host_id=?, group_id=?, favorite=?, login_command=?, "
        "terminal_color_scheme=?, protocol_options=?, updated_at=? WHERE id=?"));
    q.addBindValue(profile.name);
    q.addBindValue(connectionProtocolCode(profile.protocol));
    q.addBindValue(profile.host);
    q.addBindValue(profile.port);
    q.addBindValue(profile.username);
    q.addBindValue(sshAuthMethodCode(profile.authMethod));
    q.addBindValue(profile.privateKeyPath);
    q.addBindValue(profile.credentialRef);
    q.addBindValue(profile.jumpHostId == 0 ? QVariant() : QVariant(profile.jumpHostId));
    q.addBindValue(profile.groupId == 0 ? QVariant() : QVariant(profile.groupId));
    q.addBindValue(profile.favorite ? 1 : 0);
    q.addBindValue(profile.loginCommand);
    q.addBindValue(profile.terminalColorScheme);
    q.addBindValue(QString::fromUtf8(QJsonDocument(profile.protocolOptions).toJson(QJsonDocument::Compact)));
    q.addBindValue(nowEpochMs());
    q.addBindValue(profile.id);

    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    saveProfileTags(profile.id, profile.tags);
    return true;
}

void ProfileStore::touchLastConnected(qint64 id)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE connections SET last_connected_at=? WHERE id=?"));
    q.addBindValue(nowEpoch());
    q.addBindValue(id);
    if (!q.exec())
        m_errorString = q.lastError().text();
}

bool ProfileStore::setFavorite(qint64 id, bool favorite)
{
    if (id == 0)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE connections SET favorite=?, updated_at=? WHERE id=?"));
    q.addBindValue(favorite ? 1 : 0);
    q.addBindValue(nowEpochMs());
    q.addBindValue(id);
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    return true;
}

bool ProfileStore::saveHostFacts(qint64 connectionId, const HostFacts &facts)
{
    if (connectionId == 0)
        return false;
    QSqlQuery q(m_db);
    // INSERT OR REPLACE：同一个 connection_id 只有一行，重新探测就是整行覆盖。
    // 不涉及任何指向 host_facts 的外键，所以 REPLACE 的"先删后插"没有副作用。
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO host_facts (connection_id, os_id, os_name, pretty_name, version, codename, "
        "family, sys_name, kernel, arch, init, package_manager, has_sudo, is_container, detected_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(connectionId);
    q.addBindValue(facts.osId);
    q.addBindValue(facts.osName);
    q.addBindValue(facts.prettyName);
    q.addBindValue(facts.version);
    q.addBindValue(facts.codename);
    q.addBindValue(facts.family);
    q.addBindValue(facts.sysName);
    q.addBindValue(facts.kernel);
    q.addBindValue(facts.arch);
    q.addBindValue(facts.init);
    q.addBindValue(facts.packageManager);
    q.addBindValue(facts.hasSudo ? 1 : 0);
    q.addBindValue(facts.isContainer ? 1 : 0);
    q.addBindValue(facts.detectedAt);
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    return true;
}

namespace
{
// 列序跟 saveHostFacts()/hostFacts()/allHostFacts() 的 SELECT 保持一致。
// offset 是 os_id 在结果里的下标——allHostFacts() 比单条查询多一列
// connection_id 在开头。
HostFacts hostFactsFromRow(const QSqlQuery &q, int offset)
{
    HostFacts facts;
    facts.osId = q.value(offset + 0).toString();
    facts.osName = q.value(offset + 1).toString();
    facts.prettyName = q.value(offset + 2).toString();
    facts.version = q.value(offset + 3).toString();
    facts.codename = q.value(offset + 4).toString();
    facts.family = q.value(offset + 5).toString();
    facts.sysName = q.value(offset + 6).toString();
    facts.kernel = q.value(offset + 7).toString();
    facts.arch = q.value(offset + 8).toString();
    facts.init = q.value(offset + 9).toString();
    facts.packageManager = q.value(offset + 10).toString();
    facts.hasSudo = q.value(offset + 11).toInt() != 0;
    facts.isContainer = q.value(offset + 12).toInt() != 0;
    facts.detectedAt = q.value(offset + 13).toLongLong();
    return facts;
}
} // namespace

std::optional<HostFacts> ProfileStore::hostFacts(qint64 connectionId) const
{
    if (connectionId == 0)
        return std::nullopt;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT os_id, os_name, pretty_name, version, codename, family, sys_name, kernel, arch, init, "
        "package_manager, has_sudo, is_container, detected_at FROM host_facts WHERE connection_id=?"));
    q.addBindValue(connectionId);
    if (!q.exec() || !q.next())
        return std::nullopt;
    HostFacts facts = hostFactsFromRow(q, 0);
    if (!facts.isValid())
        return std::nullopt;
    return facts;
}

QHash<qint64, HostFacts> ProfileStore::allHostFacts() const
{
    QHash<qint64, HostFacts> result;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT connection_id, os_id, os_name, pretty_name, version, codename, family, sys_name, kernel, arch, "
        "init, package_manager, has_sudo, is_container, detected_at FROM host_facts"));
    if (!q.exec())
        return result;
    while (q.next()) {
        const qint64 connectionId = q.value(0).toLongLong();
        const HostFacts facts = hostFactsFromRow(q, 1);
        if (facts.isValid())
            result.insert(connectionId, facts);
    }
    return result;
}

bool ProfileStore::saveRemoteIdentity(qint64 connectionId, const RemoteIdentity &identity)
{
    if (connectionId == 0 || !identity.isValid())
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO remote_identity (connection_id, protocol, desktop_name, cert_common_name, "
        "width, height, agent_connected, agent_known, observed_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(connectionId);
    q.addBindValue(identity.protocol);
    q.addBindValue(identity.desktopName);
    q.addBindValue(identity.certCommonName);
    q.addBindValue(identity.width);
    q.addBindValue(identity.height);
    q.addBindValue(identity.agentConnected ? 1 : 0);
    q.addBindValue(identity.agentKnown ? 1 : 0);
    q.addBindValue(identity.observedAt);
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    return true;
}

std::optional<RemoteIdentity> ProfileStore::remoteIdentity(qint64 connectionId) const
{
    if (connectionId == 0)
        return std::nullopt;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT protocol, desktop_name, cert_common_name, width, height, agent_connected, agent_known, "
        "observed_at FROM remote_identity WHERE connection_id=?"));
    q.addBindValue(connectionId);
    if (!q.exec() || !q.next())
        return std::nullopt;
    RemoteIdentity identity;
    identity.protocol = q.value(0).toString();
    identity.desktopName = q.value(1).toString();
    identity.certCommonName = q.value(2).toString();
    identity.width = q.value(3).toInt();
    identity.height = q.value(4).toInt();
    identity.agentConnected = q.value(5).toInt() != 0;
    identity.agentKnown = q.value(6).toInt() != 0;
    identity.observedAt = q.value(7).toLongLong();
    if (!identity.isValid())
        return std::nullopt;
    return identity;
}

bool ProfileStore::targetChanged(qint64 id, const QString &host, quint16 port, const QString &username) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT host, port, username FROM connections WHERE id=?"));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return false;
    return q.value(0).toString() != host || q.value(1).toInt() != static_cast<int>(port)
           || q.value(2).toString() != username;
}

void ProfileStore::dropObservations(qint64 connectionId)
{
    for (const QString &sql : {QStringLiteral("DELETE FROM host_facts WHERE connection_id=?"),
                               QStringLiteral("DELETE FROM remote_identity WHERE connection_id=?")}) {
        QSqlQuery q(m_db);
        q.prepare(sql);
        q.addBindValue(connectionId);
        if (!q.exec())
            m_errorString = q.lastError().text();
    }
}

bool ProfileStore::removeProfile(qint64 id)
{
    recordTombstoneIfSynced(QStringLiteral("connections"), id, QStringLiteral("profile"));
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM connections WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    return true;
}

QVector<ConnectionGroup> ProfileStore::listGroups() const
{
    QVector<ConnectionGroup> result;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral(
            "SELECT id, parent_id, name, server_id, updated_at FROM groups ORDER BY name COLLATE NOCASE")))
        return result;
    while (q.next()) {
        ConnectionGroup g;
        g.id = q.value(0).toLongLong();
        g.parentId = q.value(1).toLongLong();
        g.name = q.value(2).toString();
        g.serverId = q.value(3).toString();
        g.updatedAt = q.value(4).toLongLong();
        result << g;
    }
    return result;
}

qint64 ProfileStore::addGroup(const QString &name, qint64 parentId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO groups (parent_id, name, updated_at) VALUES (?, ?, ?)"));
    q.addBindValue(parentId == 0 ? QVariant() : QVariant(parentId));
    q.addBindValue(name);
    q.addBindValue(nowEpochMs());
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool ProfileStore::removeGroup(qint64 id)
{
    if (id == 0)
        return false;

    // 整棵子树都要处理：数据库里 parent_id 是 ON DELETE CASCADE，删父分组
    // 会连子分组一起没，但"同步墓碑"和"组内连接改到未分组"这两件事不会跟着
    // 级联发生，必须对每个后代各做一遍。
    const QVector<ConnectionGroup> groups = listGroups();
    QHash<qint64, QVector<qint64>> children;
    for (const ConnectionGroup &g : groups)
        children[g.parentId].append(g.id);

    QVector<qint64> subtree;
    QSet<qint64> visited;
    QVector<qint64> stack{id};
    while (!stack.isEmpty()) {
        const qint64 current = stack.takeLast();
        if (visited.contains(current))
            continue; // 防御环形 parent_id（正常不该出现）
        visited.insert(current);
        subtree.append(current);
        stack += children.value(current);
    }

    // 组内连接改到"未分组"。**必须同时顶 updated_at**：账号同步的增量 push
    // 只看 updated_at，不动它的话别的设备上这些连接还挂在一个已经不存在的
    // 分组上，界面上看起来"分组没了但设备还在里面"。
    QStringList placeholders;
    placeholders.reserve(subtree.size());
    for (int i = 0; i < subtree.size(); ++i)
        placeholders << QStringLiteral("?");
    QSqlQuery move(m_db);
    move.prepare(QStringLiteral("UPDATE connections SET group_id=NULL, updated_at=? WHERE group_id IN (%1)")
                     .arg(placeholders.join(QStringLiteral(", "))));
    move.addBindValue(nowEpochMs());
    for (qint64 groupId : subtree)
        move.addBindValue(groupId);
    if (!move.exec()) {
        m_errorString = move.lastError().text();
        return false;
    }

    // 每个后代分组各留一条墓碑（从没同步过的没有 server_id，不会产生墓碑，
    // 见 recordTombstoneIfSynced）。必须在真正 DELETE 之前读 server_id。
    for (qint64 groupId : subtree)
        recordTombstoneIfSynced(QStringLiteral("groups"), groupId, QStringLiteral("group"));

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM groups WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    return true;
}

QStringList ProfileStore::listTags() const
{
    QStringList result;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT name FROM tags ORDER BY name COLLATE NOCASE")))
        return result;
    while (q.next())
        result << q.value(0).toString();
    return result;
}

// ============================================================
// 账号同步(Phase 6b)——core/syncclient.cpp 专用，见 profilestore.h 的注释
// ============================================================

void ProfileStore::recordTombstoneIfSynced(const QString &table, qint64 id, const QString &entityType)
{
    QSqlQuery select(m_db);
    select.prepare(QStringLiteral("SELECT server_id FROM %1 WHERE id = ?").arg(table));
    select.addBindValue(id);
    if (!select.exec() || !select.next())
        return;
    const QString serverId = select.value(0).toString();
    if (serverId.isEmpty())
        return; // 从没同步过，不用留墓碑

    QSqlQuery insert(m_db);
    insert.prepare(
        QStringLiteral("INSERT INTO sync_tombstones (entity_type, server_id, deleted_at) VALUES (?, ?, ?)"));
    insert.addBindValue(entityType);
    insert.addBindValue(serverId);
    insert.addBindValue(nowEpochMs());
    insert.exec();
}

QVector<ConnectionGroup> ProfileStore::groupsChangedSince(qint64 since) const
{
    QVector<ConnectionGroup> result;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT id, parent_id, name, server_id, updated_at FROM groups WHERE updated_at > ? ORDER BY id"));
    q.addBindValue(since);
    if (!q.exec())
        return result;
    while (q.next()) {
        ConnectionGroup g;
        g.id = q.value(0).toLongLong();
        g.parentId = q.value(1).toLongLong();
        g.name = q.value(2).toString();
        g.serverId = q.value(3).toString();
        g.updatedAt = q.value(4).toLongLong();
        result << g;
    }
    return result;
}

QVector<ConnectionProfile> ProfileStore::profilesChangedSince(qint64 since) const
{
    QVector<ConnectionProfile> result;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT %1 FROM connections WHERE updated_at > ? ORDER BY id").arg(kProfileColumns));
    q.addBindValue(since);
    if (!q.exec())
        return result;
    while (q.next()) {
        ConnectionProfile p = profileFromQuery(q);
        loadProfileTags(p);
        result << p;
    }
    return result;
}

QVector<ConnectionTag> ProfileStore::tagsChangedSince(qint64 since) const
{
    QVector<ConnectionTag> result;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id, name, server_id, updated_at FROM tags WHERE updated_at > ? ORDER BY id"));
    q.addBindValue(since);
    if (!q.exec())
        return result;
    while (q.next()) {
        ConnectionTag t;
        t.id = q.value(0).toLongLong();
        t.name = q.value(1).toString();
        t.serverId = q.value(2).toString();
        t.updatedAt = q.value(3).toLongLong();
        result << t;
    }
    return result;
}

bool ProfileStore::forgetServerId(const QString &entityType, const QString &serverId, qint64 watermarkMs)
{
    if (serverId.isEmpty())
        return false;
    // 表名只能来自这里这几条字面量，不把调用方传进来的字符串拼进 SQL。
    const QString table = entityType == QStringLiteral("group") ? QStringLiteral("groups")
        : entityType == QStringLiteral("tag")                   ? QStringLiteral("tags")
                                                                 : QStringLiteral("connections");
    QSqlQuery q(m_db);
    // MAX() 保证只往前顶——updated_at 本来就晚于水位线的话保持原值。
    q.prepare(QStringLiteral("UPDATE %1 SET server_id = NULL, updated_at = MAX(updated_at, ?)"
                             " WHERE server_id = ?")
                  .arg(table));
    q.addBindValue(watermarkMs + 1);
    q.addBindValue(serverId);
    if (!q.exec()) {
        m_errorString = q.lastError().text();
        return false;
    }
    return q.numRowsAffected() > 0;
}

QVector<ProfileStore::SyncTombstone> ProfileStore::pendingTombstones() const
{
    QVector<SyncTombstone> result;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT entity_type, server_id, deleted_at FROM sync_tombstones ORDER BY deleted_at")))
        return result;
    while (q.next()) {
        SyncTombstone t;
        t.entityType = q.value(0).toString();
        t.serverId = q.value(1).toString();
        t.deletedAt = q.value(2).toLongLong();
        result << t;
    }
    return result;
}

void ProfileStore::clearTombstones(const QStringList &serverIds)
{
    if (serverIds.isEmpty())
        return;
    QStringList placeholders;
    for (int i = 0; i < serverIds.size(); ++i)
        placeholders << QStringLiteral("?");
    QSqlQuery q(m_db);
    q.prepare(
        QStringLiteral("DELETE FROM sync_tombstones WHERE server_id IN (%1)").arg(placeholders.join(QLatin1Char(','))));
    for (const QString &id : serverIds)
        q.addBindValue(id);
    q.exec();
}

qint64 ProfileStore::findGroupIdByServerId(const QString &serverId) const
{
    if (serverId.isEmpty())
        return 0;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM groups WHERE server_id = ?"));
    q.addBindValue(serverId);
    if (!q.exec() || !q.next())
        return 0;
    return q.value(0).toLongLong();
}

qint64 ProfileStore::findProfileIdByServerId(const QString &serverId) const
{
    if (serverId.isEmpty())
        return 0;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM connections WHERE server_id = ?"));
    q.addBindValue(serverId);
    if (!q.exec() || !q.next())
        return 0;
    return q.value(0).toLongLong();
}

qint64 ProfileStore::findTagIdByServerId(const QString &serverId) const
{
    if (serverId.isEmpty())
        return 0;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM tags WHERE server_id = ?"));
    q.addBindValue(serverId);
    if (!q.exec() || !q.next())
        return 0;
    return q.value(0).toLongLong();
}

namespace
{
// pull 落地(applyRemoteGroup/Tag/Profile)专用的 LWW 判定——服务端在 push
// 时已经用同一套逻辑保护过自己那边，但 pull 是每轮同步"先拉后推"，如果
// 拉回来的服务端旧版本不分青红皂白覆盖本地，会把"刚在本地改完、还没来
// 得及推上去"的编辑冲掉(实测踩过：本地改名后立刻同步，pull 先把旧名字
// 拉回来盖掉了本地改动，push 那一步自然也就没有变化可推了)。这里补上
// 同一个方向的比较：本地这条如果比远端传来的还新(或一样新)，就跳过覆盖
// ——本地版本会在这轮同步的 push 阶段自己传上去。
qint64 localUpdatedAt(const QSqlDatabase &db, const QString &table, qint64 localId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT updated_at FROM %1 WHERE id = ?").arg(table));
    q.addBindValue(localId);
    if (!q.exec() || !q.next())
        return 0;
    return q.value(0).toLongLong();
}
} // namespace

bool ProfileStore::applyRemoteGroup(const QString &serverId, const QString &name, qint64 remoteUpdatedAt,
                                     bool deleted)
{
    const qint64 localId = findGroupIdByServerId(serverId);
    if (localId != 0 && localUpdatedAt(m_db, QStringLiteral("groups"), localId) >= remoteUpdatedAt)
        return false; // 本地更新(或一样新)，这条留给本轮同步的 push 阶段去覆盖服务端

    if (deleted) {
        if (localId != 0) {
            QSqlQuery q(m_db);
            q.prepare(QStringLiteral("DELETE FROM groups WHERE id = ?"));
            q.addBindValue(localId);
            q.exec();
        }
        return true;
    }

    QSqlQuery q(m_db);
    if (localId != 0) {
        q.prepare(QStringLiteral("UPDATE groups SET name=?, updated_at=? WHERE id=?"));
        q.addBindValue(name);
        q.addBindValue(remoteUpdatedAt);
        q.addBindValue(localId);
        q.exec();
    } else {
        q.prepare(QStringLiteral("INSERT INTO groups (name, server_id, updated_at) VALUES (?, ?, ?)"));
        q.addBindValue(name);
        q.addBindValue(serverId);
        q.addBindValue(remoteUpdatedAt);
        q.exec();
    }
    return true;
}

void ProfileStore::setGroupParentByServerId(const QString &serverId, const QString &parentServerId)
{
    const qint64 localId = findGroupIdByServerId(serverId);
    if (localId == 0)
        return;
    const qint64 parentLocalId = parentServerId.isEmpty() ? 0 : findGroupIdByServerId(parentServerId);
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE groups SET parent_id = ? WHERE id = ?"));
    q.addBindValue(parentLocalId == 0 ? QVariant() : QVariant(parentLocalId));
    q.addBindValue(localId);
    q.exec();
}

bool ProfileStore::applyRemoteTag(const QString &serverId, const QString &name, qint64 remoteUpdatedAt, bool deleted)
{
    const qint64 localId = findTagIdByServerId(serverId);
    if (localId != 0 && localUpdatedAt(m_db, QStringLiteral("tags"), localId) >= remoteUpdatedAt)
        return false; // 本地更新(或一样新)，见 applyRemoteGroup() 的注释

    if (deleted) {
        if (localId != 0) {
            QSqlQuery q(m_db);
            q.prepare(QStringLiteral("DELETE FROM tags WHERE id = ?"));
            q.addBindValue(localId);
            q.exec();
        }
        return true;
    }

    if (localId != 0) {
        QSqlQuery q(m_db);
        q.prepare(QStringLiteral("UPDATE tags SET name=?, updated_at=? WHERE id=?"));
        q.addBindValue(name);
        q.addBindValue(remoteUpdatedAt);
        q.addBindValue(localId);
        q.exec();
        return true;
    }

    // 本地可能已经有一个同名、从没同步过的 tag(联网前手动打的标签)——
    // tags.name 有 UNIQUE 约束，直接 INSERT 会撞车，按名字找到就地"认领"，
    // 而不是新插一行。
    QSqlQuery findByName(m_db);
    findByName.prepare(QStringLiteral("SELECT id FROM tags WHERE name = ? AND (server_id IS NULL OR server_id = '')"));
    findByName.addBindValue(name);
    if (findByName.exec() && findByName.next()) {
        QSqlQuery update(m_db);
        update.prepare(QStringLiteral("UPDATE tags SET server_id=?, updated_at=? WHERE id=?"));
        update.addBindValue(serverId);
        update.addBindValue(remoteUpdatedAt);
        update.addBindValue(findByName.value(0).toLongLong());
        update.exec();
        return true;
    }

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral("INSERT INTO tags (name, server_id, updated_at) VALUES (?, ?, ?)"));
    insert.addBindValue(name);
    insert.addBindValue(serverId);
    insert.addBindValue(remoteUpdatedAt);
    insert.exec();
    return true;
}

bool ProfileStore::applyRemoteProfile(const ConnectionProfile &remote, const QString &groupServerId,
                                       const QStringList &tagServerIds, bool deleted)
{
    const qint64 localId = findProfileIdByServerId(remote.serverId);
    if (localId != 0 && localUpdatedAt(m_db, QStringLiteral("connections"), localId) >= remote.updatedAt)
        return false; // 本地更新(或一样新)，见 applyRemoteGroup() 的注释

    if (deleted) {
        if (localId != 0) {
            QSqlQuery q(m_db);
            q.prepare(QStringLiteral("DELETE FROM connections WHERE id = ?"));
            q.addBindValue(localId);
            q.exec();
        }
        return true;
    }

    const qint64 groupLocalId = groupServerId.isEmpty() ? 0 : findGroupIdByServerId(groupServerId);

    // tagServerIds -> 标签名列表：saveProfileTags() 现有实现是按 name 关联的
    // (跟本地手动打标签走同一套)，这里转换一下，不用另开一套按 id 关联的
    // 存储路径。
    QStringList tagNames;
    for (const QString &tagServerId : tagServerIds) {
        const qint64 tagId = findTagIdByServerId(tagServerId);
        if (tagId == 0)
            continue; // 正常不该发生——SyncClient 保证 tags 先于 profiles 落地，防御一下
        QSqlQuery q(m_db);
        q.prepare(QStringLiteral("SELECT name FROM tags WHERE id = ?"));
        q.addBindValue(tagId);
        if (q.exec() && q.next())
            tagNames << q.value(0).toString();
    }

    QSqlQuery q(m_db);
    if (localId != 0) {
        // 另一台设备把连接改到了别的目标——本机缓存的系统信息同样作废。
        if (targetChanged(localId, remote.host, remote.port, remote.username))
            dropObservations(localId);
        q.prepare(QStringLiteral(
            "UPDATE connections SET name=?, protocol=?, host=?, port=?, username=?, auth_method=?, "
            "private_key_path=?, group_id=?, favorite=?, login_command=?, terminal_color_scheme=?, "
            "protocol_options=?, updated_at=? WHERE id=?"));
        q.addBindValue(remote.name);
        q.addBindValue(connectionProtocolCode(remote.protocol));
        q.addBindValue(remote.host);
        q.addBindValue(remote.port);
        q.addBindValue(remote.username);
        q.addBindValue(sshAuthMethodCode(remote.authMethod));
        q.addBindValue(remote.privateKeyPath);
        q.addBindValue(groupLocalId == 0 ? QVariant() : QVariant(groupLocalId));
        q.addBindValue(remote.favorite ? 1 : 0);
        q.addBindValue(remote.loginCommand);
        q.addBindValue(remote.terminalColorScheme);
        q.addBindValue(QString::fromUtf8(QJsonDocument(remote.protocolOptions).toJson(QJsonDocument::Compact)));
        q.addBindValue(remote.updatedAt);
        q.addBindValue(localId);
        if (q.exec())
            saveProfileTags(localId, tagNames);
        return true;
    }

    q.prepare(QStringLiteral(
        "INSERT INTO connections (name, protocol, host, port, username, auth_method, private_key_path, "
        "group_id, favorite, login_command, terminal_color_scheme, protocol_options, created_at, updated_at, "
        "server_id) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(remote.name);
    q.addBindValue(connectionProtocolCode(remote.protocol));
    q.addBindValue(remote.host);
    q.addBindValue(remote.port);
    q.addBindValue(remote.username);
    q.addBindValue(sshAuthMethodCode(remote.authMethod));
    q.addBindValue(remote.privateKeyPath);
    q.addBindValue(groupLocalId == 0 ? QVariant() : QVariant(groupLocalId));
    q.addBindValue(remote.favorite ? 1 : 0);
    q.addBindValue(remote.loginCommand);
    q.addBindValue(remote.terminalColorScheme);
    q.addBindValue(QString::fromUtf8(QJsonDocument(remote.protocolOptions).toJson(QJsonDocument::Compact)));
    // created_at：本地第一次见到这条，没有比远端 updated_at 更好的近似值。
    q.addBindValue(remote.updatedAt);
    q.addBindValue(remote.updatedAt);
    q.addBindValue(remote.serverId);
    if (q.exec())
        saveProfileTags(q.lastInsertId().toLongLong(), tagNames);
    return true;
}

void ProfileStore::setProfileJumpHostByServerId(const QString &serverId, const QString &jumpHostServerId)
{
    const qint64 localId = findProfileIdByServerId(serverId);
    if (localId == 0)
        return;
    const qint64 jumpHostLocalId = jumpHostServerId.isEmpty() ? 0 : findProfileIdByServerId(jumpHostServerId);
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE connections SET jump_host_id = ? WHERE id = ?"));
    q.addBindValue(jumpHostLocalId == 0 ? QVariant() : QVariant(jumpHostLocalId));
    q.addBindValue(localId);
    q.exec();
}

qint64 ProfileStore::findTagIdByName(const QString &name) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM tags WHERE name = ?"));
    q.addBindValue(name);
    if (!q.exec() || !q.next())
        return 0;
    return q.value(0).toLongLong();
}

namespace
{
QString serverIdForLocalId(const QSqlDatabase &db, const QString &table, qint64 localId)
{
    if (localId == 0)
        return QString();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT server_id FROM %1 WHERE id = ?").arg(table));
    q.addBindValue(localId);
    if (!q.exec() || !q.next())
        return QString();
    return q.value(0).toString();
}
} // namespace

QString ProfileStore::groupServerId(qint64 localId) const
{
    return serverIdForLocalId(m_db, QStringLiteral("groups"), localId);
}

QString ProfileStore::profileServerId(qint64 localId) const
{
    return serverIdForLocalId(m_db, QStringLiteral("connections"), localId);
}

QString ProfileStore::tagServerId(qint64 localId) const
{
    return serverIdForLocalId(m_db, QStringLiteral("tags"), localId);
}

void ProfileStore::setGroupServerId(qint64 localId, const QString &serverId, qint64 remoteUpdatedAt)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE groups SET server_id=?, updated_at=? WHERE id=?"));
    q.addBindValue(serverId);
    q.addBindValue(remoteUpdatedAt);
    q.addBindValue(localId);
    q.exec();
}

void ProfileStore::setProfileServerId(qint64 localId, const QString &serverId, qint64 remoteUpdatedAt)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE connections SET server_id=?, updated_at=? WHERE id=?"));
    q.addBindValue(serverId);
    q.addBindValue(remoteUpdatedAt);
    q.addBindValue(localId);
    q.exec();
}

void ProfileStore::setTagServerId(qint64 localId, const QString &serverId, qint64 remoteUpdatedAt)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE tags SET server_id=?, updated_at=? WHERE id=?"));
    q.addBindValue(serverId);
    q.addBindValue(remoteUpdatedAt);
    q.addBindValue(localId);
    q.exec();
}
