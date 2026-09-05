#include "core/syncclient.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QSettings>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include "core/connectionprofile.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"

namespace
{
// 自托管场景没有官方默认地址——先写死占位值，Phase 6b 范围明确不包含
// "服务器地址可配置"这个 UI，见 docs/ARCHITECTURE.md Phase 6b 条目。
// 临时指向本地测试服务器，方便你自己在真实 UI 里测登录/同步——正式上线前
// 记得换回真实域名(还要照 Phase 6b 那条已知限制补一个地址可配置的设置项)。
constexpr const char *kServerBaseUrl = "http://127.0.0.1:8811";

// 一台设备只登录一个账号，不需要像 ConnectionProfile::credentialRef 那样
// 每条连接各分配一个 key。
const QString kRefreshTokenKey = QStringLiteral("tatoterm-sync-refresh-token");

constexpr int kAutoSyncIntervalMs = 5 * 60 * 1000;

// 本地 updated_at(groups/tags/connections)用毫秒精度存(见 profilestore.cpp
// 的 nowEpochMs() 注释)——秒级精度在"短时间内连续同步"这种场景下会跟服务端
// (Django auto_now，微秒精度)的 updated_at 撞到同一秒，导致 LWW 判定时
// "本地明明更晚，却因为截断成同一秒而判负"，实测(headless 联调)真的踩到过。
qint64 isoToEpochMs(const QString &iso)
{
    QDateTime dt = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(iso, Qt::ISODate);
    if (!dt.isValid()) {
        dt = QDateTime::fromString(iso.left(19), QStringLiteral("yyyy-MM-ddTHH:mm:ss"));
        dt.setTimeZone(QTimeZone::UTC);
    }
    return dt.toUTC().toMSecsSinceEpoch();
}

QString epochMsToIso(qint64 epochMs)
{
    return QDateTime::fromMSecsSinceEpoch(epochMs, QTimeZone::UTC).toString(Qt::ISODateWithMs);
}

QNetworkRequest jsonRequest(const QString &path, const QString &accessToken = QString())
{
    QNetworkRequest request(QUrl(QString::fromLatin1(kServerBaseUrl) + path));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (!accessToken.isEmpty())
        request.setRawHeader("Authorization", "Bearer " + accessToken.toUtf8());
    return request;
}

QJsonObject readJsonObject(QNetworkReply *reply)
{
    return QJsonDocument::fromJson(reply->readAll()).object();
}
} // namespace

SyncClient::SyncClient(ProfileStore *store, CredentialStore *credentials, QObject *parent)
    : QObject(parent), m_store(store), m_credentials(credentials)
{
    m_network = new QNetworkAccessManager(this);
    m_autoSyncTimer = new QTimer(this);
    m_autoSyncTimer->setInterval(kAutoSyncIntervalMs);
    connect(m_autoSyncTimer, &QTimer::timeout, this, &SyncClient::syncNow);
}

SyncClient::~SyncClient() = default;

qint64 SyncClient::lastSyncedAt() const
{
    return QSettings().value(QStringLiteral("sync/lastSyncedAt"), 0).toLongLong();
}

void SyncClient::restoreSession()
{
    m_email = QSettings().value(QStringLiteral("sync/email")).toString();
    m_credentials->load(kRefreshTokenKey, [this](bool ok, QString secret) {
        if (!ok || secret.isEmpty())
            return;
        m_refreshToken = secret;
        refreshAccessToken([this](bool refreshed) {
            if (refreshed) {
                startAutoSyncTimer();
                fetchProfile();
            } else {
                handleAuthFailure(); // refresh token 已经失效(比如服务端吊销了)，退回未登录
            }
        });
    });
}

QString SyncClient::serverBaseUrl() const
{
    return QString::fromLatin1(kServerBaseUrl);
}

void SyncClient::checkServerReachable()
{
    // /api/auth/token/ 只收 POST，GET 会回 405——但只要收到了 HTTP 响应就
    // 说明连得通，不需要专门开一个健康检查端点；DNS 解析失败/连接被拒/
    // 超时这些走 network-level error，不会有 HttpStatusCodeAttribute。
    QNetworkReply *reply = m_network->get(jsonRequest(QStringLiteral("/api/auth/token/")));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const bool reachable = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
        emit serverReachabilityChecked(reachable);
    });
}

void SyncClient::fetchProfile()
{
    QNetworkReply *reply = m_network->get(jsonRequest(QStringLiteral("/api/me/"), m_accessToken));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return; // 静默失败，昵称拿不到就继续用邮箱兜底，不打断登录/恢复会话主流程
        m_nickname = readJsonObject(reply).value(QStringLiteral("nickname")).toString();
        emit profileUpdated();
    });
}

void SyncClient::login(const QString &email, const QString &password, bool rememberMe)
{
    // 请求体的 key 是 "email"，不是 "username"——djangorestframework-simplejwt
    // 的 TokenObtainPairSerializer 是照着服务端 User.USERNAME_FIELD 自动生成
    // 请求字段名的，服务端(accounts.User)登录身份是邮箱，见
    // docs/SERVER_ARCHITECTURE.md。
    const QJsonObject body{{QStringLiteral("email"), email}, {QStringLiteral("password"), password}};
    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/auth/token/")),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, email, rememberMe]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit loginFinished(false, reply->errorString());
            return;
        }
        const QJsonObject obj = readJsonObject(reply);
        const QString access = obj.value(QStringLiteral("access")).toString();
        const QString refresh = obj.value(QStringLiteral("refresh")).toString();
        if (access.isEmpty() || refresh.isEmpty()) {
            emit loginFinished(false, tr("服务器返回的登录响应不完整"));
            return;
        }
        m_accessToken = access;
        m_refreshToken = refresh;
        m_email = email;
        if (rememberMe) {
            QSettings().setValue(QStringLiteral("sync/email"), email);
            m_credentials->store(kRefreshTokenKey, refresh, [this](bool ok, QString error) {
                if (!ok)
                    emit syncFinished(false, tr("登录成功，但保存登录状态到系统密钥链失败：%1").arg(error));
            });
        }
        startAutoSyncTimer();
        fetchProfile();
        emit loginFinished(true, QString());
        syncNow();
    });
}

void SyncClient::logout()
{
    stopAutoSyncTimer();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_email.clear();
    m_nickname.clear();
    m_credentials->remove(kRefreshTokenKey);
    QSettings().remove(QStringLiteral("sync/email"));
    emit logoutFinished();
}

void SyncClient::handleAuthFailure()
{
    stopAutoSyncTimer();
    m_accessToken.clear();
    m_refreshToken.clear();
    m_credentials->remove(kRefreshTokenKey);
    emit syncFinished(false, tr("登录状态已失效，请重新登录"));
}

void SyncClient::startAutoSyncTimer()
{
    if (!m_autoSyncTimer->isActive())
        m_autoSyncTimer->start();
}

void SyncClient::stopAutoSyncTimer()
{
    m_autoSyncTimer->stop();
}

void SyncClient::refreshAccessToken(const std::function<void(bool ok)> &onDone)
{
    if (m_refreshToken.isEmpty()) {
        onDone(false);
        return;
    }
    const QJsonObject body{{QStringLiteral("refresh"), m_refreshToken}};
    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/auth/token/refresh/")),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onDone]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            onDone(false);
            return;
        }
        const QString access = readJsonObject(reply).value(QStringLiteral("access")).toString();
        if (access.isEmpty()) {
            onDone(false);
            return;
        }
        m_accessToken = access;
        onDone(true);
    });
}

void SyncClient::syncNow()
{
    if (m_syncInProgress)
        return; // 定时器跟手动"立即同步"撞一起——直接忽略，不排队
    if (!isLoggedIn())
        return;
    m_syncInProgress = true;
    emit syncStarted();

    if (m_accessToken.isEmpty()) {
        refreshAccessToken([this](bool ok) {
            if (!ok) {
                m_syncInProgress = false;
                handleAuthFailure();
                return;
            }
            performPull(false);
        });
        return;
    }
    performPull(false);
}

void SyncClient::performPull(bool isRetryAfterRefresh)
{
    QUrl url(QString::fromLatin1(kServerBaseUrl) + QStringLiteral("/api/sync/pull/"));
    QUrlQuery query;
    if (lastSyncedAt() > 0)
        query.addQueryItem(QStringLiteral("since"), epochMsToIso(lastSyncedAt()));
    url.setQuery(query);

    QNetworkRequest request = jsonRequest(QStringLiteral("/api/sync/pull/"), m_accessToken);
    request.setUrl(url);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, isRetryAfterRefresh]() {
        reply->deleteLater();
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (statusCode == 401 && !isRetryAfterRefresh) {
            refreshAccessToken([this](bool ok) {
                if (!ok) {
                    m_syncInProgress = false;
                    handleAuthFailure();
                    return;
                }
                performPull(true);
            });
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            m_syncInProgress = false;
            emit syncFinished(false, reply->errorString());
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        // 水位线用服务端自己吐出来的 server_time，不用本地墙钟——两台设备
        // 时钟不同步的话，用本地时间当水位线可能会漏拉服务端在"本地时间"
        // 和"服务端真实时间"之间发生的变更(客户端时钟偏快的场景)。
        m_pendingWatermarkMs = isoToEpochMs(root.value(QStringLiteral("server_time")).toString());
        applyEntitiesPayload(root);
        performPush();
    });
}

void SyncClient::applyEntitiesPayload(const QJsonObject &payload)
{
    // 落地顺序：groups → tags → profiles，profiles 引用的 group/tag
    // server_id 要求这时候已经在本地有对应行(见 profilestore.h 的注释)。
    // groups/profiles 各自先"第一遍 upsert(自引用字段留空)"，再"第二遍
    // 回填 parent/jump_host"，应对同一批里父子一起是新建的情况。

    const QJsonArray groups = payload.value(QStringLiteral("groups")).toArray();
    QSet<QString> appliedGroupIds; // 第一遍真的落地了(没被本地 LWW 挡下)的那些，第二遍只处理这些
    for (const QJsonValue &v : groups) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        const QString serverId = o.value(QStringLiteral("id")).toString();
        if (m_store->applyRemoteGroup(serverId, o.value(QStringLiteral("name")).toString(),
                                       isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()), deleted))
            appliedGroupIds.insert(serverId);
    }
    for (const QJsonValue &v : groups) {
        const QJsonObject o = v.toObject();
        const QString serverId = o.value(QStringLiteral("id")).toString();
        if (!o.value(QStringLiteral("deleted_at")).isNull() || !appliedGroupIds.contains(serverId))
            continue;
        const QJsonValue parent = o.value(QStringLiteral("parent"));
        m_store->setGroupParentByServerId(serverId, parent.isNull() ? QString() : parent.toString());
    }

    const QJsonArray tags = payload.value(QStringLiteral("tags")).toArray();
    for (const QJsonValue &v : tags) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        m_store->applyRemoteTag(o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("name")).toString(),
                                 isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()), deleted);
    }

    const QJsonArray profiles = payload.value(QStringLiteral("profiles")).toArray();
    QSet<QString> appliedProfileIds;
    for (const QJsonValue &v : profiles) {
        const QJsonObject o = v.toObject();
        const bool deleted = !o.value(QStringLiteral("deleted_at")).isNull();
        ConnectionProfile p;
        p.serverId = o.value(QStringLiteral("id")).toString();
        p.name = o.value(QStringLiteral("name")).toString();
        p.protocol = connectionProtocolFromCode(o.value(QStringLiteral("protocol")).toString());
        p.host = o.value(QStringLiteral("host")).toString();
        p.port = static_cast<quint16>(o.value(QStringLiteral("port")).toInt());
        p.username = o.value(QStringLiteral("username")).toString();
        p.authMethod = sshAuthMethodFromCode(o.value(QStringLiteral("auth_method")).toString());
        p.privateKeyPath = o.value(QStringLiteral("private_key_path")).toString();
        p.favorite = o.value(QStringLiteral("favorite")).toBool();
        p.loginCommand = o.value(QStringLiteral("login_command")).toString();
        p.terminalColorScheme = o.value(QStringLiteral("terminal_color_scheme")).toString();
        p.protocolOptions = o.value(QStringLiteral("protocol_options")).toObject();
        p.updatedAt = isoToEpochMs(o.value(QStringLiteral("updated_at")).toString());

        const QJsonValue group = o.value(QStringLiteral("group"));
        QStringList tagServerIds;
        for (const QJsonValue &t : o.value(QStringLiteral("tags")).toArray())
            tagServerIds << t.toString();

        if (m_store->applyRemoteProfile(p, group.isNull() ? QString() : group.toString(), tagServerIds, deleted))
            appliedProfileIds.insert(p.serverId);
    }
    for (const QJsonValue &v : profiles) {
        const QJsonObject o = v.toObject();
        if (!o.value(QStringLiteral("deleted_at")).isNull() ||
            !appliedProfileIds.contains(o.value(QStringLiteral("id")).toString()))
            continue;
        const QJsonValue jumpHost = o.value(QStringLiteral("jump_host"));
        m_store->setProfileJumpHostByServerId(o.value(QStringLiteral("id")).toString(),
                                               jumpHost.isNull() ? QString() : jumpHost.toString());
    }
}

void SyncClient::performPush()
{
    const qint64 since = lastSyncedAt();
    const QVector<ConnectionGroup> groups = m_store->groupsChangedSince(since);
    const QVector<ConnectionTag> tags = m_store->tagsChangedSince(since);
    const QVector<ConnectionProfile> profiles = m_store->profilesChangedSince(since);
    const QVector<ProfileStore::SyncTombstone> tombstones = m_store->pendingTombstones();

    // 本地还没同步过(serverId 为空)的记录，这次要生成一个 wire UUID 带上去
    // ——changedSince() 已经保证"没有 serverId 的记录必定包含在这个结果集
    // 里"(首次同步 watermark 是 0；之后新建的记录 updated_at 必然晚于上次
    // 同步水位)，所以互相引用(比如父子分组一起新建)的另一方也在同一批里，
    // 能在这份映射里查到，不用担心引用到"还没决定 wire id"的记录。
    QHash<qint64, QString> newGroupServerIds, newTagServerIds, newProfileServerIds;
    for (const ConnectionGroup &g : groups)
        if (g.serverId.isEmpty())
            newGroupServerIds[g.id] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    for (const ConnectionTag &t : tags)
        if (t.serverId.isEmpty())
            newTagServerIds[t.id] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    for (const ConnectionProfile &p : profiles)
        if (p.serverId.isEmpty())
            newProfileServerIds[p.id] = QUuid::createUuid().toString(QUuid::WithoutBraces);

    auto resolveGroupServerId = [&](qint64 localId) -> QString {
        if (localId == 0)
            return QString();
        if (newGroupServerIds.contains(localId))
            return newGroupServerIds.value(localId);
        return m_store->groupServerId(localId);
    };
    auto resolveProfileServerId = [&](qint64 localId) -> QString {
        if (localId == 0)
            return QString();
        if (newProfileServerIds.contains(localId))
            return newProfileServerIds.value(localId);
        return m_store->profileServerId(localId);
    };
    auto resolveTagServerId = [&](qint64 localId) -> QString {
        if (localId == 0)
            return QString();
        if (newTagServerIds.contains(localId))
            return newTagServerIds.value(localId);
        return m_store->tagServerId(localId);
    };

    // wire id -> local id，push 响应回来后用它把服务端确认的信息(尤其是
    // 新分配的 serverId)写回本地对应的那一行。
    QHash<QString, qint64> groupWireIdToLocalId, tagWireIdToLocalId, profileWireIdToLocalId;

    QJsonArray groupsJson;
    for (const ConnectionGroup &g : groups) {
        const QString wireId = g.serverId.isEmpty() ? newGroupServerIds.value(g.id) : g.serverId;
        groupWireIdToLocalId[wireId] = g.id;
        QJsonObject o;
        o[QStringLiteral("id")] = wireId;
        o[QStringLiteral("name")] = g.name;
        o[QStringLiteral("updated_at")] = epochMsToIso(g.updatedAt);
        const QString parentServerId = resolveGroupServerId(g.parentId);
        if (!parentServerId.isEmpty())
            o[QStringLiteral("parent")] = parentServerId;
        groupsJson.append(o);
    }

    QJsonArray tagsJson;
    for (const ConnectionTag &t : tags) {
        const QString wireId = t.serverId.isEmpty() ? newTagServerIds.value(t.id) : t.serverId;
        tagWireIdToLocalId[wireId] = t.id;
        QJsonObject o;
        o[QStringLiteral("id")] = wireId;
        o[QStringLiteral("name")] = t.name;
        o[QStringLiteral("updated_at")] = epochMsToIso(t.updatedAt);
        tagsJson.append(o);
    }

    QJsonArray profilesJson;
    for (const ConnectionProfile &p : profiles) {
        const QString wireId = p.serverId.isEmpty() ? newProfileServerIds.value(p.id) : p.serverId;
        profileWireIdToLocalId[wireId] = p.id;
        QJsonObject o;
        o[QStringLiteral("id")] = wireId;
        o[QStringLiteral("name")] = p.name;
        o[QStringLiteral("protocol")] = connectionProtocolCode(p.protocol);
        o[QStringLiteral("host")] = p.host;
        o[QStringLiteral("port")] = p.port;
        o[QStringLiteral("username")] = p.username;
        o[QStringLiteral("auth_method")] = sshAuthMethodCode(p.authMethod);
        o[QStringLiteral("private_key_path")] = p.privateKeyPath;
        const QString groupServerId = resolveGroupServerId(p.groupId);
        if (!groupServerId.isEmpty())
            o[QStringLiteral("group")] = groupServerId;
        const QString jumpHostServerId = resolveProfileServerId(p.jumpHostId);
        if (!jumpHostServerId.isEmpty())
            o[QStringLiteral("jump_host")] = jumpHostServerId;
        QJsonArray tagIds;
        for (const QString &tagName : p.tags) {
            const QString tagServerId = resolveTagServerId(m_store->findTagIdByName(tagName));
            if (!tagServerId.isEmpty())
                tagIds.append(tagServerId);
        }
        o[QStringLiteral("tags")] = tagIds;
        o[QStringLiteral("favorite")] = p.favorite;
        o[QStringLiteral("login_command")] = p.loginCommand;
        o[QStringLiteral("terminal_color_scheme")] = p.terminalColorScheme;
        o[QStringLiteral("protocol_options")] = p.protocolOptions;
        o[QStringLiteral("updated_at")] = epochMsToIso(p.updatedAt);
        profilesJson.append(o);
    }

    // 墓碑——本地已经真删了的行，服务端那边要补一条"deleted_at 非空"的
    // upsert 才能软删+传播给其它设备；partial 更新，其它字段不用带全，
    // 也不进 groupWireIdToLocalId 这些映射(本地已经没有对应行了)。
    QStringList tombstoneServerIds;
    for (const ProfileStore::SyncTombstone &t : tombstones) {
        QJsonObject o;
        o[QStringLiteral("id")] = t.serverId;
        o[QStringLiteral("deleted_at")] = epochMsToIso(t.deletedAt);
        o[QStringLiteral("updated_at")] = epochMsToIso(t.deletedAt);
        tombstoneServerIds << t.serverId;
        if (t.entityType == QStringLiteral("group"))
            groupsJson.append(o);
        else if (t.entityType == QStringLiteral("tag"))
            tagsJson.append(o);
        else if (t.entityType == QStringLiteral("profile"))
            profilesJson.append(o);
    }

    QJsonObject body;
    body[QStringLiteral("groups")] = groupsJson;
    body[QStringLiteral("tags")] = tagsJson;
    body[QStringLiteral("profiles")] = profilesJson;

    QNetworkReply *reply = m_network->post(jsonRequest(QStringLiteral("/api/sync/push/"), m_accessToken),
                                            QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, groupWireIdToLocalId, tagWireIdToLocalId, profileWireIdToLocalId, tombstoneServerIds]() {
                reply->deleteLater();
                if (reply->error() != QNetworkReply::NoError) {
                    m_syncInProgress = false;
                    emit syncFinished(false, reply->errorString());
                    return;
                }

                const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
                const QJsonObject applied = root.value(QStringLiteral("applied")).toObject();

                for (const QJsonValue &v : applied.value(QStringLiteral("groups")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const qint64 localId = groupWireIdToLocalId.value(o.value(QStringLiteral("id")).toString(), 0);
                    if (localId != 0)
                        m_store->setGroupServerId(localId, o.value(QStringLiteral("id")).toString(),
                                                   isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
                }
                for (const QJsonValue &v : applied.value(QStringLiteral("tags")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const qint64 localId = tagWireIdToLocalId.value(o.value(QStringLiteral("id")).toString(), 0);
                    if (localId != 0)
                        m_store->setTagServerId(localId, o.value(QStringLiteral("id")).toString(),
                                                 isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
                }
                for (const QJsonValue &v : applied.value(QStringLiteral("profiles")).toArray()) {
                    const QJsonObject o = v.toObject();
                    const qint64 localId = profileWireIdToLocalId.value(o.value(QStringLiteral("id")).toString(), 0);
                    if (localId != 0)
                        m_store->setProfileServerId(localId, o.value(QStringLiteral("id")).toString(),
                                                     isoToEpochMs(o.value(QStringLiteral("updated_at")).toString()));
                }

                applyEntitiesPayload(root.value(QStringLiteral("conflicts")).toObject());

                m_store->clearTombstones(tombstoneServerIds);
                m_syncInProgress = false;
                // 水位线用 performPull() 里记的服务端 server_time，不用本地
                // 墙钟——见那边的注释。
                QSettings().setValue(QStringLiteral("sync/lastSyncedAt"), m_pendingWatermarkMs);
                emit syncFinished(true, QString());
            });
}
