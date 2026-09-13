#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

#include "team/teammodels.h"

class SyncClient;

// 团队的本地存储——Phase 9 是纯内存模拟；Phase 8c 把内部实现换成"本地缓存
// (仍然是纯内存 QVector，没有落盘)+ 通过 SyncClient 参与 pull/push 的实体"，
// 但对外的公开方法签名保持不变(见类里每个方法的注释)，UI 层
// (TeamListPanel/TeamDetailPanel/CreateTeamDialog/InviteMembersDialog/
// TeamView)不需要任何改动。
//
// 设计上的关键简化——"我的团队" vs "搜索结果"这两个概念不再是两份互相独立
// 手工维护的列表：服务端只会把"跟我相关"(我是成员或被邀请)的团队 pull 给我
// (见 server/teams/api.py TeamsPullView 的 queryset 注释)，没有"浏览全部团队"
// 这个端点。所以：
//   - m_teams 是唯一的、由同步驱动的团队集合(每个 Team 带完整 members)；
//     myTeams() 从这里"计算"出来(我在其中有一条 Active 成员关系的团队)，
//     不再是一份手工同步的副本。
//   - m_searchableTeams 保留下来只是为了不改 searchTeams() 的返回类型/调用
//     方式——但这一轮的服务端压根没有"搜索我不在其中的团队"这个能力，所以
//     它永远是空的，searchTeams() 也就永远返回空结果。这是这一轮服务端设计
//     带来的已知限制，不是这里漏接了什么，见 syncclient.cpp 的相关注释。
//
// 当前用户是谁不再是硬编码的"刘振"——currentUserName()/currentUserEmail()
// 两个静态方法的返回值由 attachSyncClient() 接上真实登录状态后动态更新(见
// .cpp)，未登录时是空字符串。之所以还留着"静态方法"这个形状，是因为
// TeamDetailPanel 直接以 TeamStore::currentUserEmail() 的方式调用，不能改
// 签名(见"这轮不做"约束)。
class TeamStore : public QObject
{
    Q_OBJECT

public:
    explicit TeamStore(QObject *parent = nullptr);

    static QString currentUserName();
    static QString currentUserEmail();

    // 我已加入的团队——即 m_teams 里"我有一条 status=Active 的成员关系"的那些。
    QVector<Team> myTeams() const;
    // 搜索"我没加入的团队"——见类注释，这一轮永远返回空(没有对应的服务端
    // 能力)，保留方法签名不变纯粹是为了不动 UI 层。
    QVector<Team> searchTeams(const QString &keyword) const;

    bool hasPendingJoinRequest(const QString &teamId) const;

    std::optional<Team> findTeam(const QString &teamId) const;

    // ---- 变更操作：全部会 emit teamsChanged()，并且(除 requestJoin() 外，
    // 见其注释)在 attachSyncClient() 接上真实 SyncClient 后额外调一次
    // syncNow()，让"对方需要尽快看到"的操作不用等 5 分钟自动同步 ----

    // 对未加入的团队标记"申请加入"——这一步在这一轮的服务端设计下没有
    // 真实的同步通道：server/teams/api.py 里新建一条 membership 无条件要求
    // 当前用户已经是该团队的 admin(见 _push_memberships)，自己给自己申请
    // 加入没有对应的服务端路径，只能继续纯本地标记，不推送。调用方(UI)
    // 完全感知不到这个差异，行为跟 Phase 9 时一样。
    QString requestJoin(const QString &teamId);

    // 新建团队，当前用户是唯一成员且是管理员，返回新团队 id。
    QString createTeam(const QString &name, const QString &org, const QString &description, bool requiresApproval);

    // 编辑团队资料(名称/组织/描述/加入方式)——服务端只允许 created_by 本人改
    // 这些字段(见 server/teams/api.py 的权限校验)，非管理员调用这个方法在本地
    // 会被拒绝(返回 false)，不产生一条注定被服务端打回的 push。
    bool updateTeamProfile(const QString &teamId, const QString &name, const QString &org,
                            const QString &description, bool requiresApproval);

    // 把每个邮箱地址加成 PendingInvite 状态的成员——note 只是 UI 侧一句话，
    // 没有真实的发信通道，这里直接忽略。
    bool inviteMembers(const QString &teamId, const QStringList &emails, const QString &note);

    bool removeMember(const QString &teamId, const QString &email);

    // 解散团队——直接从本地整个移除，push 时补一条团队级墓碑。
    bool dissolveTeam(const QString &teamId);

    // 退出团队——移除当前用户的成员身份。管理员退出前必须先转让管理员这条
    // 规则是 UI 层面的把关(TeamDetailPanel)，这里只做"移除一个成员身份"的
    // 原始操作，不在 store 层面强制校验角色。
    bool leaveTeam(const QString &teamId);

    // 配合消息中心"申请"卡片：把申请人加成 Active 成员；也被"接受邀请"
    // (MessageStore::acceptInvite())复用——那种情况下 email 是当前用户自己，
    // 会命中"已存在的 PendingInvite 行翻正"这条分支，而不是新建一行(新建
    // 一行给自己在服务端会被拒绝，见 teammodels.h TeamMember::synced 的
    // 注释)。
    bool approveJoinRequest(const QString &teamId, const QString &email, const QString &name);

    // 接上真实登录/同步——ConnectionManagerView 构造时调一次。传 nullptr
    // 等于解除绑定(理论上不会真的这么用，防御性支持)。
    void attachSyncClient(SyncClient *client);

    // ---- 账号同步(Phase 8c)专用，只有 core/syncclient.cpp 调这些 ----

    struct TeamTombstone
    {
        QString id;
        qint64 deletedAt = 0;
    };
    struct MembershipTombstone
    {
        QString id;
        QString teamId;
        qint64 deletedAt = 0;
    };

    // 自 sinceMs 起有改动的团队(仅团队自身字段，不含成员)。
    QVector<Team> teamsChangedSince(qint64 sinceMs) const;
    // 自 sinceMs 起有改动的成员关系，跨团队展开成一份扁平列表。
    QVector<TeamMember> membershipsChangedSince(qint64 sinceMs) const;

    QVector<TeamTombstone> pendingTeamTombstones() const;
    QVector<MembershipTombstone> pendingMembershipTombstones() const;
    void clearTeamTombstones(const QStringList &ids);
    void clearMembershipTombstones(const QStringList &ids);

    // pull 落地，LWW：本地这条如果比 remote.updatedAt 还新(或一样新)，跳过
    // 不覆盖，返回 false。applyRemoteTeam() 只处理团队自身字段(不碰
    // members)；applyRemoteMembership() 要求对应的 team 在本地已经存在(调用
    // 方保证先应用完全部 teams 再应用 memberships，跟 profile 同步"先 group
    // 后 profile"是同一个顺序要求)。
    bool applyRemoteTeam(const Team &remote, bool deleted);
    bool applyRemoteMembership(const QString &teamId, const TeamMember &remote, bool deleted);

    // push 成功后标记为已同步，不重新触发 LWW 比较。
    void markTeamSynced(const QString &teamId, qint64 remoteUpdatedAt);
    void markMembershipSynced(const QString &teamId, const QString &membershipId, qint64 remoteUpdatedAt);

    // 一批远端改动已经落地完了——SyncClient 在 applyTeamsPayload() 末尾调一次。
    // applyRemoteTeam()/applyRemoteMembership() 故意不逐条 emit：一次 pull 可能
    // 几百条，逐条发信号会让团队列表/成员表重建 N 次；改由调用方在整批结束后
    // 补发一次(而且只在真的落地了至少一条时发，不然每 5 分钟一轮的自动同步
    // 会白白重建一次列表、把用户正在看的选中态/滚动位置顶掉)。
    // 不发这个信号的话，另一台设备/网页上加的团队要等用户重新打开窗口才看得
    // 到——TeamStore 是纯内存、列表只在 teamsChanged() 里重载。
    void notifyRemoteChangesApplied();

signals:
    void teamsChanged();

private:
    Team *findTeamMutable(const QString &teamId);
    TeamMember *findMemberMutable(Team &team, const QString &email);
    void recordTeamTombstoneIfSynced(const Team &team);
    void recordMembershipTombstoneIfSynced(const QString &teamId, const TeamMember &member);
    void requestSyncIfAttached();

    QVector<Team> m_teams;
    QVector<Team> m_searchableTeams; // 见类注释——这一轮恒为空
    QSet<QString> m_pendingJoinRequestTeamIds;

    QVector<TeamTombstone> m_pendingTeamTombstones;
    QVector<MembershipTombstone> m_pendingMembershipTombstones;

    SyncClient *m_syncClient = nullptr;
};
