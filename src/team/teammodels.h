#pragma once

#include <QString>
#include <QVector>

// 团队模块的数据形状——Phase 9 定了 UI 形状(见
// design/TatoTerm_7/TatoTerm UI v2.dc.html 7a 节"03 团队")，Phase 8c 接了真实
// 服务端同步(server/teams/models.py 的 Team/TeamMembership)。

enum class TeamRole { Admin, Member };
enum class MemberStatus { Active, PendingInvite };

QString teamRoleCode(TeamRole role);       // "admin"/"member"，跟服务端字段值一致
TeamRole teamRoleFromCode(const QString &code);
QString memberStatusCode(MemberStatus status); // "active"/"pending_invite"
MemberStatus memberStatusFromCode(const QString &code);

// 对应服务端 TeamMembership 一行。id 是这一行的稳定身份，本地新建时用
// QUuid::createUuid() 铸造，直接当服务端主键用(跟 KbDocument 同一个简化，见
// kbdocument.h 的类注释)——不需要像 ConnectionProfile 那样维护"本地 id ->
// 服务端 id"的映射表。
struct TeamMember
{
    QString id;
    // 所属团队 id——服务端 team 外键。放在这里(而不是只让外层 Team::id 隐式
    // 表达)是因为 TeamStore::membershipsChangedSince() 要把各个团队的成员
    // 展开成一份扁平列表交给 SyncClient 推送，每一条都需要独立带上它属于
    // 哪个团队。
    QString teamId;
    QString name;
    QString email;
    TeamRole role = TeamRole::Member;
    qint64 joinedAt = 0; // epoch ms；PendingInvite 状态下是"邀请发出"的时间，不是"加入"的时间
    MemberStatus status = MemberStatus::Active;

    qint64 updatedAt = 0; // LWW 依据，本地铸造/每次改动都要打新
    // 服务端 invite_email——邀请了一个当时还没能解析出 user id 的邮箱时填，
    // 对方(此前已注册或稍后注册)被服务端回填 user 之后，服务端会清空这个
    // 字段；这里跟着服务端语义同步存一份，主要是展示/调试用，本地逻辑不
    // 依赖它。
    QString inviteEmail;
    // 服务端 user 的整数 id，0 = 未知/对方还没被解析成真实用户。本地不用它
    // 做任何判断(团队模块里"是不是我自己"统一按 email 比较，见
    // TeamStore::currentUserEmail())，纯粹是把服务端字段原样存一份。
    int userId = 0;
    // 这一行有没有在服务端存在过——决定 push 时这一行能带哪些字段：服务端
    // 对"自己编辑自己的 membership"限制得很严(只能碰 status/deleted_at，见
    // server/teams/api.py _push_memberships 的 _self_edit_touches_protected_field)，
    // 一条从没同步过的新行(邀请/建团队时铸造的)则需要带全字段。见
    // syncclient.cpp performTeamsPush() 的序列化逻辑。
    bool synced = false;
};

struct Team
{
    QString id; // 团队 UUID，createTeam() 时铸造，直接当 wire id 用(同上)
    QString name;
    QString org;
    QString description;
    qint64 createdAt = 0;
    qint64 updatedAt = 0; // LWW 依据
    bool requiresApproval = true; // 加入方式：true=需审批，false=仅邀请
    QVector<TeamMember> members;  // 完整成员名单——只有已加入的团队才有(未加入时看不到名单，人数走 memberCount)
    int memberCount = 0;          // 展示用人数：已加入团队里等于 members.size()，搜索结果里的未加入团队没有名单，靠这个字段单独维护
    TeamRole myRole = TeamRole::Member; // 当前用户在这个团队里的角色，纯展示用的便捷字段
    int sharedDocCount = 0;             // 仅用于列表/详情展示的模拟数字，这一轮不接知识库真实数据
    // 这个团队有没有在服务端存在过——只用来决定 dissolveTeam() 要不要留一条
    // 墓碑(从没同步过的团队，服务端不知道它存在，删了不用告诉任何人)，跟
    // TeamMember::synced 是同一个用途，见那边的注释。
    bool synced = false;
};
