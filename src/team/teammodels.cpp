#include "team/teammodels.h"

QString teamRoleCode(TeamRole role)
{
    return role == TeamRole::Admin ? QStringLiteral("admin") : QStringLiteral("member");
}

TeamRole teamRoleFromCode(const QString &code)
{
    return code == QStringLiteral("admin") ? TeamRole::Admin : TeamRole::Member;
}

QString memberStatusCode(MemberStatus status)
{
    return status == MemberStatus::PendingInvite ? QStringLiteral("pending_invite") : QStringLiteral("active");
}

MemberStatus memberStatusFromCode(const QString &code)
{
    return code == QStringLiteral("pending_invite") ? MemberStatus::PendingInvite : MemberStatus::Active;
}
