#pragma once

#include <QHash>
#include <QSqlDatabase>
#include <QString>
#include <QVector>
#include <optional>

#include "core/connectionprofile.h"
#include "core/hostfacts.h"
#include "core/remoteidentity.h"

// SQLite 落地的连接配置存储——分组树、标签(多对多)、连接各自建表。
//
// 为什么是 SQLite 不是 QSettings：设计稿里主机列表要撑几百台、按分组/
// 标签/协议筛选、按 token(`group:xxx proto:ssh 文本`)搜索，这种索引查询
// QSettings 的键值结构做不了，SQLite 是更合适的选择(见 docs/ARCHITECTURE.md
// 第 1 节)。Phase 0 只建表 + 提供基础 CRUD，token 搜索解析是 Phase 1
// (connectionmanager/searchquery.*)的工作。
class ProfileStore
{
public:
    ProfileStore();
    ~ProfileStore();

    // 打开(不存在则创建)数据库文件并建表。dbPath 留空时使用
    // QStandardPaths::AppDataLocation 下的默认路径。失败返回 false，
    // 原因见 errorString()。
    bool open(const QString &dbPath = QString());
    QString errorString() const { return m_errorString; }

    QVector<ConnectionProfile> listProfiles() const;
    std::optional<ConnectionProfile> findProfile(qint64 id) const;

    // 忽略传入 profile 里的 id/createdAt/updatedAt，成功返回新分配的 id，
    // 失败返回 0(原因见 errorString())。
    qint64 addProfile(ConnectionProfile profile);
    bool updateProfile(const ConnectionProfile &profile);
    bool removeProfile(qint64 id);
    // 只更新 last_connected_at 这一列，不走 updateProfile()——那个方法的
    // UPDATE 语句里压根没有这一列(见 profilestore.cpp)，连接成功不会走
    // updateProfile()，用一个单独的轻量方法，也避免用可能过期的 profile
    // 副本覆盖掉其它字段。
    void touchLastConnected(qint64 id);
    // 连接列表星标列直接调这个，不走 updateProfile()——后者要整行写一遍，
    // 而且调用方还拿着一份可能过期的 profile 副本。注意 updated_at 要跟着
    // 改：收藏是同步字段，不更新的话这次改动不会被增量 push 选中。
    bool setFavorite(qint64 id, bool favorite);

    // ---- 目标系统的探测缓存（本机，不参与账号同步）----
    //
    // 为什么单独一张表、而不是给 connections 加几列：这些字段是"这台机器上次
    // 连上去时是什么样"的本机观测结果，不是用户的配置。跟着账号同步推到
    // 服务端没有意义（换台设备重新探测一次就有了），还会把 sync 协议和
    // server/ 的模型一起拖下水。换 host/port/username 时这里会被清掉，见
    // updateProfile()。
    bool saveHostFacts(qint64 connectionId, const HostFacts &facts);
    std::optional<HostFacts> hostFacts(qint64 connectionId) const;
    // 列表一次性把全部主机的事实读出来（一条查询，别在每行里查一次）。
    QHash<qint64, HostFacts> allHostFacts() const;

    // 远程桌面（RDP/VNC/SPICE）的远端标识——同样是本机观测缓存，不参与同步。
    // 没有可执行通道的协议只能拿到这些（见 core/remoteidentity.h）。
    bool saveRemoteIdentity(qint64 connectionId, const RemoteIdentity &identity);
    std::optional<RemoteIdentity> remoteIdentity(qint64 connectionId) const;

    QVector<ConnectionGroup> listGroups() const;
    qint64 addGroup(const QString &name, qint64 parentId = 0);
    bool removeGroup(qint64 id);

    QStringList listTags() const;

    // ---- 账号同步(Phase 6b)专用，只有 core/syncclient.cpp 调这些 ----

    struct SyncTombstone
    {
        QString entityType; // "group" | "tag" | "profile"
        QString serverId;
        qint64 deletedAt = 0;
    };

    // 自 since(epoch 秒，0=全量)起有改动(新建/编辑)的记录，不含已删除的
    // (那部分在 pendingTombstones() 里)。
    QVector<ConnectionGroup> groupsChangedSince(qint64 since) const;
    QVector<ConnectionProfile> profilesChangedSince(qint64 since) const;
    QVector<ConnectionTag> tagsChangedSince(qint64 since) const;

    // removeProfile()/removeGroup() 内部会在真正 DELETE 之前自动记一条墓碑
    // (仅当该行 server_id 非空，即之前同步过)；这两个方法给 SyncClient 在
    // push 时读取/清理用，调用方不需要手动维护墓碑。
    QVector<SyncTombstone> pendingTombstones() const;
    void clearTombstones(const QStringList &serverIds);

    // pull 落地：按 serverId upsert 本地记录；deleted=true 时本地硬删(若
    // 存在)。内部会做 LWW 比较——本地这条如果比 remoteUpdatedAt 还新(或
    // 一样新)，直接跳过不覆盖(本地版本留给这轮同步的 push 阶段去覆盖服务
    // 端)，返回 false；调用方(SyncClient)据此判断"这条到底有没有真的被
    // pull 覆盖"，返回 true 才需要接着调 setGroupParentByServerId()/
    // setProfileJumpHostByServerId() 回填 parent/jumpHost——否则会出现
    // "name 被 LWW 保护住了，parent 却还是被 pull 覆盖掉"这种半覆盖的
    // 不一致状态。
    //
    // 同一批 pull 里父分组/跳板机可能跟子项一起是新建的，存在"被引用的
    // 那条还没落地"的先后问题，所以 parent/jumpHost 这两个自引用字段特意
    // 不在 applyRemoteGroup()/applyRemoteProfile() 里直接处理——调用方分
    // 两遍：第一遍所有行 upsert 完(parent/jumpHost 传空)，第二遍再回填，
    // 这时同批次里引用的 serverId 必定已经有本地行。group/tag 对 profile
    // 没有这个问题(profiles 处理顺序本来就排在 groups/tags 之后)，可以
    // 直接传。
    bool applyRemoteGroup(const QString &serverId, const QString &name, qint64 remoteUpdatedAt, bool deleted);
    void setGroupParentByServerId(const QString &serverId, const QString &parentServerId);
    bool applyRemoteTag(const QString &serverId, const QString &name, qint64 remoteUpdatedAt, bool deleted);
    bool applyRemoteProfile(const ConnectionProfile &remote, const QString &groupServerId,
                            const QStringList &tagServerIds, bool deleted);
    void setProfileJumpHostByServerId(const QString &serverId, const QString &jumpHostServerId);

    // push 成功后，把本地新建/编辑的记录打上服务端确认的 serverId/updatedAt。
    void setGroupServerId(qint64 localId, const QString &serverId, qint64 remoteUpdatedAt);
    void setProfileServerId(qint64 localId, const QString &serverId, qint64 remoteUpdatedAt);
    void setTagServerId(qint64 localId, const QString &serverId, qint64 remoteUpdatedAt);

    // 服务端明确拒收了这条 push（现在只有一种情况：它的 server_id 在服务端属于
    // **别的账号**——本机换过账号时，本地会留着上一个账号分配的那个 UUID）。
    // 做两件事：清掉 server_id（下一轮 push 会像新记录一样给它生成一个全新的
    // UUID），并把 updated_at 顶到 watermarkMs 之后。
    //
    // 两件都必需：不清 server_id，每轮都拿那个坏 id 去撞服务端主键（那里只会回
    // 500，用户看到的是"同步失败"且待同步计数永远清不掉——实测踩过）；只清
    // server_id 不顶 updated_at，它会落在水位线之下、下一轮**根本不会被选中
    // 重推**（push 只看 updated_at > 水位线），这条连接就静默地再也同步不上去了。
    //
    // watermarkMs 传本轮的水位线（m_pendingWatermarkMs），0 表示还不知道水位线
    // （那就只清 server_id）。
    // entityType 跟 SyncTombstone 一致："group" | "tag" | "profile"。
    bool forgetServerId(const QString &entityType, const QString &serverId, qint64 watermarkMs = 0);

    // FK 重映射用，0 = 未找到。
    qint64 findGroupIdByServerId(const QString &serverId) const;
    qint64 findProfileIdByServerId(const QString &serverId) const;
    qint64 findTagIdByServerId(const QString &serverId) const;
    qint64 findTagIdByName(const QString &name) const;

    // push 组 payload 用——local id 反查 serverId，空字符串 = 这条还没同步过。
    QString groupServerId(qint64 localId) const;
    QString profileServerId(qint64 localId) const;
    QString tagServerId(qint64 localId) const;

private:
    bool ensureSchema();
    bool columnExists(const QString &table, const QString &column) const;
    void loadProfileTags(ConnectionProfile &profile) const;
    void saveProfileTags(qint64 profileId, const QStringList &tags);
    qint64 ensureTagId(const QString &tagName);
    void recordTombstoneIfSynced(const QString &table, qint64 id, const QString &entityType);
    // 连接目标（host/port/username）变了之后，之前探测到的是另一台机器的
    // 信息，必须丢掉——只改名字/分组/标签不算。系统事实和远端标识一起丢。
    bool targetChanged(qint64 id, const QString &host, quint16 port, const QString &username) const;
    void dropObservations(qint64 connectionId);

    QSqlDatabase m_db;
    QString m_connectionName;
    mutable QString m_errorString;
};
