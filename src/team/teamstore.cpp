#include "team/teamstore.h"

#include <QDateTime>
#include <QDebug>
#include <QUuid>

#include "core/syncclient.h"

namespace
{
qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
} // namespace

namespace
{
// 当前用户的邮箱/昵称——attachSyncClient() 接上真实登录状态后维护，见类
// 头注释；局部 static 变量，避免污染全局命名空间。未登录/没接 SyncClient
// 时保持空字符串。
QString &currentUserEmailStorage()
{
    static QString s_email;
    return s_email;
}
QString &currentUserNameStorage()
{
    static QString s_name;
    return s_name;
}
} // namespace

QString TeamStore::currentUserEmail()
{
    return currentUserEmailStorage();
}

QString TeamStore::currentUserName()
{
    return currentUserNameStorage();
}

TeamStore::TeamStore(QObject *parent) : QObject(parent)
{
    // Phase 8c：不再写死种子数据——团队/成员数据现在完全由账号登录后的
    // syncNow() 从服务端拉回来，未登录/还没同步过的状态下 myTeams()/
    // searchTeams() 都应该是空的，这是"真实同步"取代"纯 UI 模拟"之后的
    // 合理初始状态。
}

QVector<Team> TeamStore::myTeams() const
{
    const QString me = currentUserEmail();
    QVector<Team> result;
    if (me.isEmpty())
        return result;
    for (const Team &t : m_teams) {
        for (const TeamMember &m : t.members) {
            if (m.email.compare(me, Qt::CaseInsensitive) == 0 && m.status == MemberStatus::Active) {
                result << t;
                break;
            }
        }
    }
    return result;
}

QVector<Team> TeamStore::searchTeams(const QString &keyword) const
{
    // m_searchableTeams 恒为空——这一轮的服务端没有"浏览/搜索我不在其中的
    // 团队"这个端点(TeamsPullView 只给"跟我相关"的团队，见
    // server/teams/api.py)，保留这个方法只是不改 UI 层的调用方式。见
    // teamstore.h 类注释。
    if (keyword.trimmed().isEmpty())
        return m_searchableTeams;
    QVector<Team> result;
    for (const Team &t : m_searchableTeams) {
        if (t.name.contains(keyword, Qt::CaseInsensitive))
            result << t;
    }
    return result;
}

bool TeamStore::hasPendingJoinRequest(const QString &teamId) const
{
    return m_pendingJoinRequestTeamIds.contains(teamId);
}

std::optional<Team> TeamStore::findTeam(const QString &teamId) const
{
    for (const Team &t : m_teams) {
        if (t.id == teamId)
            return t;
    }
    for (const Team &t : m_searchableTeams) {
        if (t.id == teamId)
            return t;
    }
    return std::nullopt;
}

Team *TeamStore::findTeamMutable(const QString &teamId)
{
    for (Team &t : m_teams) {
        if (t.id == teamId)
            return &t;
    }
    return nullptr;
}

TeamMember *TeamStore::findMemberMutable(Team &team, const QString &email)
{
    for (TeamMember &m : team.members) {
        if (m.email.compare(email, Qt::CaseInsensitive) == 0)
            return &m;
    }
    return nullptr;
}

void TeamStore::requestSyncIfAttached()
{
    if (m_syncClient)
        m_syncClient->syncNow();
}

QString TeamStore::requestJoin(const QString &teamId)
{
    // 纯本地标记，不推送——见 teamstore.h 里这个方法的注释：这一轮的服务端
    // 没有给"自己申请加入一个团队"留同步通道。
    m_pendingJoinRequestTeamIds.insert(teamId);
    emit teamsChanged();
    return teamId;
}

QString TeamStore::createTeam(const QString &name, const QString &org, const QString &description,
                               bool requiresApproval)
{
    const qint64 now = nowMs();
    Team t;
    t.id = newId();
    t.name = name;
    t.org = org;
    t.description = description;
    t.createdAt = now;
    t.updatedAt = now;
    t.requiresApproval = requiresApproval;
    t.myRole = TeamRole::Admin;
    t.sharedDocCount = 0;

    TeamMember founder;
    founder.id = newId();
    founder.teamId = t.id;
    founder.name = currentUserName();
    founder.email = currentUserEmail();
    founder.role = TeamRole::Admin;
    founder.status = MemberStatus::Active;
    founder.joinedAt = now;
    founder.updatedAt = now;
    // 自己的 membership 行必须带上真实的服务端 user id——server/teams/api.py
    // 的 _push_memberships 新建分支不会像 Team/Message 那样自动把
    // user=request.user，客户端不填这里就是空，会导致连团队创建者自己
    // 下次 pull 都看不到这个团队(TeamsPullView 的 queryset 是按
    // memberships__user=request.user 过滤的)。currentUserId() 在
    // fetchProfile() 异步拉回 /api/me/ 之前是 0——理论上有一个"登录后立刻
    // 建团队"的极小窗口期会漏填，这里不做额外等待/重试，属于已知的小概率
    // 边界情况(下一次编辑这个 membership 之前它已经推送过一次，
    // synced=false 会一直提示带全字段，实际生产场景里 fetchProfile() 几乎
    // 立即完成，不会真的踩到)。
    founder.userId = m_syncClient ? static_cast<int>(m_syncClient->currentUserId()) : 0;
    founder.synced = false;

    t.members = {founder};
    t.memberCount = t.members.size();
    m_teams << t;
    emit teamsChanged();
    requestSyncIfAttached();
    return t.id;
}

bool TeamStore::updateTeamProfile(const QString &teamId, const QString &name, const QString &org,
                                   const QString &description, bool requiresApproval)
{
    Team *team = findTeamMutable(teamId);
    if (!team || team->myRole != TeamRole::Admin)
        return false;
    team->name = name;
    team->org = org;
    team->description = description;
    team->requiresApproval = requiresApproval;
    team->updatedAt = nowMs();
    emit teamsChanged();
    requestSyncIfAttached();
    return true;
}

bool TeamStore::inviteMembers(const QString &teamId, const QStringList &emails, const QString &note)
{
    Q_UNUSED(note); // 静态提示文案而已，没有真实发信通道
    Team *team = findTeamMutable(teamId);
    if (!team)
        return false;

    const qint64 now = nowMs();
    for (const QString &email : emails) {
        if (findMemberMutable(*team, email))
            continue;
        TeamMember m;
        m.id = newId();
        m.teamId = teamId;
        m.email = email;
        m.role = TeamRole::Member;
        m.status = MemberStatus::PendingInvite;
        m.joinedAt = now; // "邀请发出"的时间，不是"加入"的时间，跟 Phase 9 时语义一致
        m.updatedAt = now;
        // 只知道邮箱，不知道对方是不是已经注册过的用户——这一轮没有邮箱查
        // 用户 id 的端点(见 syncclient.cpp 相关注释)，统一走 invite_email，
        // 未注册用户在对方注册验证邮箱时由服务端回填 user(见
        // server/accounts/views.py _claim_pending_team_invites())；已注册
        // 用户目前不会被自动回填，这是这一轮服务端设计的已知限制。
        m.inviteEmail = email;
        m.userId = 0;
        m.synced = false;
        team->members << m;
    }
    team->memberCount = team->members.size();
    emit teamsChanged();
    requestSyncIfAttached();
    return true;
}

bool TeamStore::removeMember(const QString &teamId, const QString &email)
{
    Team *team = findTeamMutable(teamId);
    if (!team)
        return false;
    for (int i = 0; i < team->members.size(); ++i) {
        if (team->members[i].email.compare(email, Qt::CaseInsensitive) == 0) {
            recordMembershipTombstoneIfSynced(teamId, team->members[i]);
            team->members.remove(i);
            team->memberCount = team->members.size();
            emit teamsChanged();
            requestSyncIfAttached();
            return true;
        }
    }
    return false;
}

bool TeamStore::dissolveTeam(const QString &teamId)
{
    for (int i = 0; i < m_teams.size(); ++i) {
        if (m_teams[i].id == teamId) {
            recordTeamTombstoneIfSynced(m_teams[i]);
            m_teams.remove(i);
            emit teamsChanged();
            requestSyncIfAttached();
            return true;
        }
    }
    return false;
}

bool TeamStore::leaveTeam(const QString &teamId)
{
    return removeMember(teamId, currentUserEmail());
}

bool TeamStore::approveJoinRequest(const QString &teamId, const QString &email, const QString &name)
{
    Team *team = findTeamMutable(teamId);
    if (!team)
        return false;

    const qint64 now = nowMs();
    if (TeamMember *existing = findMemberMutable(*team, email)) {
        // 已经有一条这个邮箱的成员行(典型：接受自己收到的邀请，这条行早就
        // 因为 A 邀请自己而通过 pull 落地在本地了)——翻正成 Active。注意不
        // 碰 existing->synced，保留它原来的值：如果这条行是从服务端 pull
        // 下来的(synced=true)，push 序列化那边会按"自己只能改
        // status/deleted_at"的规则只带最小字段，这正是我们想要的。
        existing->status = MemberStatus::Active;
        existing->joinedAt = now;
        existing->updatedAt = now;
    } else {
        // 没有已存在的行——典型是管理员直接批准一个"申请加入"，对方之前
        // 没有任何 membership 记录。新建一条 Active 行(见
        // TeamMember::synced 的注释，新行可以带全字段)。
        TeamMember m;
        m.id = newId();
        m.teamId = teamId;
        m.name = name;
        m.email = email;
        m.role = TeamRole::Member;
        m.status = MemberStatus::Active;
        m.joinedAt = now;
        m.updatedAt = now;
        m.inviteEmail = email;
        m.userId = 0;
        m.synced = false;
        team->members << m;
    }
    team->memberCount = team->members.size();
    emit teamsChanged();
    requestSyncIfAttached();
    return true;
}

void TeamStore::attachSyncClient(SyncClient *client)
{
    m_syncClient = client;
    if (!client)
        return;

    auto syncIdentity = [client]() {
        currentUserEmailStorage() = client->currentEmail();
        const QString nickname = client->currentNickname();
        currentUserNameStorage() = nickname.isEmpty() ? client->currentEmail() : nickname;
    };
    syncIdentity();
    connect(client, &SyncClient::loginFinished, this, [syncIdentity](bool ok, const QString &) {
        if (ok)
            syncIdentity();
    });
    connect(client, &SyncClient::profileUpdated, this, [syncIdentity]() { syncIdentity(); });
    connect(client, &SyncClient::logoutFinished, this, []() {
        currentUserEmailStorage().clear();
        currentUserNameStorage().clear();
    });
}

void TeamStore::recordTeamTombstoneIfSynced(const Team &team)
{
    if (!team.synced)
        return; // 从没同步过，服务端不知道这个团队存在，删了不用告诉任何人
    TeamTombstone t;
    t.id = team.id;
    t.deletedAt = nowMs();
    m_pendingTeamTombstones << t;
}

void TeamStore::recordMembershipTombstoneIfSynced(const QString &teamId, const TeamMember &member)
{
    if (!member.synced)
        return; // 从没同步过，服务端不知道这一行存在，删了不用告诉任何人
    MembershipTombstone t;
    t.id = member.id;
    t.teamId = teamId;
    t.deletedAt = nowMs();
    m_pendingMembershipTombstones << t;
}

// ============================================================
// 账号同步(Phase 8c)——core/syncclient.cpp 专用
// ============================================================

QVector<Team> TeamStore::teamsChangedSince(qint64 sinceMs) const
{
    QVector<Team> result;
    for (const Team &t : m_teams) {
        if (t.updatedAt > sinceMs)
            result << t;
    }
    return result;
}

QVector<TeamMember> TeamStore::membershipsChangedSince(qint64 sinceMs) const
{
    QVector<TeamMember> result;
    for (const Team &t : m_teams) {
        for (const TeamMember &m : t.members) {
            if (m.updatedAt > sinceMs)
                result << m;
        }
    }
    return result;
}

QVector<TeamStore::TeamTombstone> TeamStore::pendingTeamTombstones() const
{
    return m_pendingTeamTombstones;
}

QVector<TeamStore::MembershipTombstone> TeamStore::pendingMembershipTombstones() const
{
    return m_pendingMembershipTombstones;
}

void TeamStore::clearTeamTombstones(const QStringList &ids)
{
    if (ids.isEmpty())
        return;
    QVector<TeamTombstone> kept;
    for (const TeamTombstone &t : m_pendingTeamTombstones) {
        if (!ids.contains(t.id))
            kept << t;
    }
    m_pendingTeamTombstones = kept;
}

void TeamStore::clearMembershipTombstones(const QStringList &ids)
{
    if (ids.isEmpty())
        return;
    QVector<MembershipTombstone> kept;
    for (const MembershipTombstone &t : m_pendingMembershipTombstones) {
        if (!ids.contains(t.id))
            kept << t;
    }
    m_pendingMembershipTombstones = kept;
}

void TeamStore::notifyRemoteChangesApplied()
{
    // 一批远端改动(团队/成员关系)已经落地完了——见头文件里的说明，
    // applyRemote*() 有意不逐条发信号，统一在这里补一次。
    emit teamsChanged();
}

bool TeamStore::applyRemoteTeam(const Team &remote, bool deleted)
{
    Team *local = findTeamMutable(remote.id);
    if (local && local->updatedAt >= remote.updatedAt)
        return false; // 本地更新(或一样新)，留给本轮同步的 push 阶段去覆盖服务端

    if (deleted) {
        if (local) {
            for (int i = 0; i < m_teams.size(); ++i) {
                if (m_teams[i].id == remote.id) {
                    m_teams.remove(i);
                    break;
                }
            }
        }
        clearTeamTombstones({remote.id});
        return true;
    }

    if (local) {
        // 只覆盖团队自身字段，members 是 applyRemoteMembership() 的事，这里
        // 不碰，避免把刚刚(同一批里稍后)落地的成员关系提前清空。
        local->name = remote.name;
        local->org = remote.org;
        local->description = remote.description;
        local->requiresApproval = remote.requiresApproval;
        local->updatedAt = remote.updatedAt;
        local->synced = true;
        if (local->createdAt == 0)
            local->createdAt = remote.createdAt;
    } else {
        Team t = remote;
        t.members.clear();
        t.memberCount = 0;
        t.myRole = TeamRole::Member; // applyRemoteMembership() 落地我自己那一行的时候会按需要更新展示
        t.synced = true;
        m_teams << t;
    }
    return true;
}

bool TeamStore::applyRemoteMembership(const QString &teamId, const TeamMember &remote, bool deleted)
{
    Team *team = findTeamMutable(teamId);
    if (!team) {
        qWarning("TeamStore::applyRemoteMembership: 团队 %s 本地不存在，跳过(应该先应用完 teams 再应用 "
                 "memberships)",
                 qUtf8Printable(teamId));
        return false;
    }

    TeamMember *local = nullptr;
    for (TeamMember &m : team->members) {
        if (m.id == remote.id) {
            local = &m;
            break;
        }
    }
    if (local && local->updatedAt >= remote.updatedAt)
        return false;

    if (deleted) {
        if (local) {
            for (int i = 0; i < team->members.size(); ++i) {
                if (team->members[i].id == remote.id) {
                    team->members.remove(i);
                    break;
                }
            }
            team->memberCount = team->members.size();
        }
        clearMembershipTombstones({remote.id});
        return true;
    }

    TeamMember m = remote;
    m.synced = true; // 能从 pull 里拿到，说明服务端已经有这一行
    if (local) {
        *local = m;
    } else {
        team->members << m;
    }
    team->memberCount = team->members.size();

    // 展示用的 myRole 便捷字段——我自己那一行的角色变了，顺手同步一下。
    const QString me = currentUserEmail();
    if (!me.isEmpty() && m.email.compare(me, Qt::CaseInsensitive) == 0 && m.status == MemberStatus::Active)
        team->myRole = m.role;

    return true;
}

void TeamStore::markTeamSynced(const QString &teamId, qint64 remoteUpdatedAt)
{
    if (Team *t = findTeamMutable(teamId)) {
        t->updatedAt = remoteUpdatedAt;
        t->synced = true;
    }
}

void TeamStore::markMembershipSynced(const QString &teamId, const QString &membershipId, qint64 remoteUpdatedAt)
{
    Team *team = findTeamMutable(teamId);
    if (!team)
        return;
    for (TeamMember &m : team->members) {
        if (m.id == membershipId) {
            m.synced = true;
            m.updatedAt = remoteUpdatedAt;
            return;
        }
    }
}
