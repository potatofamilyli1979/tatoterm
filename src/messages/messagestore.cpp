#include "messages/messagestore.h"

#include <QDateTime>
#include <QUuid>

#include "core/syncclient.h"
#include "team/teamstore.h"

namespace
{
qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

// 合成"邀请"消息用的固定命名空间 UUID，配合 QUuid::createUuidV5()——同一个
// membershipId 任何时候派生出来的消息 id 都一样，天然幂等，也允许同一个人
// 的多台设备各自合成、pull 回来时按 id 天然去重。随便选的一个固定值，只要
// 全局唯一就行，不需要有什么特殊含义。
const QUuid kInviteMessageNamespace(QStringLiteral("{6b1b6f2e-1a86-4d8a-9f0b-6c9a2b9e3b7a}"));
} // namespace

MessageStore::MessageStore(TeamStore *teamStore, QObject *parent) : QObject(parent), m_teamStore(teamStore)
{
    // Phase 8c：不再写死种子数据——见 teamstore.cpp 构造函数的同一条注释，
    // 消息中心现在完全由 syncNow() 从服务端拉回来的数据(以及
    // ensureInviteMessage() 合成的邀请通知)驱动。
}

QVector<Message> MessageStore::all() const
{
    return m_messages;
}

QVector<Message> MessageStore::byCategory(MessageCategory category) const
{
    QVector<Message> result;
    for (const Message &m : m_messages) {
        if (m.category == category)
            result << m;
    }
    return result;
}

int MessageStore::unreadCount() const
{
    int count = 0;
    for (const Message &m : m_messages) {
        if (!m.read)
            ++count;
    }
    return count;
}

int MessageStore::pendingApplyCount(const QString &teamId) const
{
    int count = 0;
    for (const Message &m : m_messages) {
        if (m.category == MessageCategory::Apply && m.teamId == teamId && !m.resolved)
            ++count;
    }
    return count;
}

Message *MessageStore::findById(const QString &id)
{
    for (Message &m : m_messages) {
        if (m.id == id)
            return &m;
    }
    return nullptr;
}

void MessageStore::recordTombstoneIfSynced(const Message &message)
{
    if (!message.synced)
        return;
    MessageTombstone t;
    t.id = message.id;
    t.deletedAt = nowMs();
    m_pendingTombstones << t;
}

void MessageStore::markRead(const QString &id)
{
    Message *m = findById(id);
    if (!m || m->read)
        return;
    m->read = true;
    m->updatedAt = nowMs();
    emit messagesChanged();
    if (m_syncClient)
        m_syncClient->syncNow();
}

void MessageStore::markAllRead()
{
    bool changed = false;
    const qint64 now = nowMs();
    for (Message &m : m_messages) {
        if (!m.read) {
            m.read = true;
            m.updatedAt = now;
            changed = true;
        }
    }
    if (changed) {
        emit messagesChanged();
        if (m_syncClient)
            m_syncClient->syncNow();
    }
}

void MessageStore::remove(const QString &id)
{
    for (int i = 0; i < m_messages.size(); ++i) {
        if (m_messages[i].id == id) {
            recordTombstoneIfSynced(m_messages[i]);
            m_messages.remove(i);
            emit messagesChanged();
            if (m_syncClient)
                m_syncClient->syncNow();
            return;
        }
    }
}

void MessageStore::clearRead()
{
    const int before = m_messages.size();
    QVector<Message> kept;
    for (const Message &m : m_messages) {
        if (!m.read)
            kept << m;
        else
            recordTombstoneIfSynced(m);
    }
    m_messages = kept;
    if (m_messages.size() != before) {
        emit messagesChanged();
        if (m_syncClient)
            m_syncClient->syncNow();
    }
}

void MessageStore::acceptInvite(const QString &id)
{
    Message *m = findById(id);
    if (!m || m->category != MessageCategory::Invite || m->resolved)
        return;
    if (m_teamStore)
        m_teamStore->approveJoinRequest(m->teamId, TeamStore::currentUserEmail(), TeamStore::currentUserName());
    m->resolved = true;
    m->read = true;
    m->resolutionText = tr("已接受");
    m->updatedAt = nowMs();
    emit messagesChanged();
    if (m_syncClient)
        m_syncClient->syncNow();
}

void MessageStore::declineInvite(const QString &id, const QString &reason)
{
    Message *m = findById(id);
    if (!m || m->category != MessageCategory::Invite || m->resolved)
        return;
    m->resolved = true;
    m->read = true;
    m->resolutionText = reason.isEmpty() ? tr("已拒绝") : tr("已拒绝 · %1").arg(reason);
    m->updatedAt = nowMs();
    emit messagesChanged();
    if (m_syncClient)
        m_syncClient->syncNow();
}

void MessageStore::approveApply(const QString &id)
{
    Message *m = findById(id);
    if (!m || m->category != MessageCategory::Apply || m->resolved)
        return;
    if (m_teamStore)
        m_teamStore->approveJoinRequest(m->teamId, m->fromEmail, m->fromName);
    m->resolved = true;
    m->read = true;
    m->resolutionText = tr("已同意");
    m->updatedAt = nowMs();
    emit messagesChanged();
    if (m_syncClient)
        m_syncClient->syncNow();
}

void MessageStore::rejectApply(const QString &id, const QString &reason)
{
    Message *m = findById(id);
    if (!m || m->category != MessageCategory::Apply || m->resolved)
        return;
    m->resolved = true;
    m->read = true;
    m->resolutionText = reason.isEmpty() ? tr("已拒绝") : tr("已拒绝 · %1").arg(reason);
    m->updatedAt = nowMs();
    emit messagesChanged();
    if (m_syncClient)
        m_syncClient->syncNow();
}

void MessageStore::attachSyncClient(SyncClient *client)
{
    m_syncClient = client;
}

void MessageStore::ensureInviteMessage(const QString &teamId, const QString &teamName, const QString &membershipId)
{
    const QString id = QUuid::createUuidV5(kInviteMessageNamespace, membershipId).toString(QUuid::WithoutBraces);
    if (findById(id))
        return; // 已经合成过，幂等

    Message m;
    m.id = id;
    m.category = MessageCategory::Invite;
    m.title = teamName.isEmpty() ? tr("你收到一条团队邀请") : tr("%1 邀请你加入").arg(teamName);
    // 服务端的 TeamMembership 没有"谁邀请的"这个字段(见 teams/models.py)，
    // 这里只能带上团队名，带不出邀请人是谁——已知限制，见类注释。
    m.body = tr("请到\"团队\"页查看详情后接受或拒绝。");
    m.timestamp = nowMs();
    m.teamId = teamId;
    m.read = false;
    m.resolved = false;
    m.updatedAt = nowMs();
    m.synced = false;
    m_messages << m;
    emit messagesChanged();
    if (m_syncClient)
        m_syncClient->syncNow();
}

// ============================================================
// 账号同步(Phase 8c)——core/syncclient.cpp 专用
// ============================================================

QVector<Message> MessageStore::messagesChangedSince(qint64 sinceMs) const
{
    QVector<Message> result;
    for (const Message &m : m_messages) {
        if (m.updatedAt > sinceMs)
            result << m;
    }
    return result;
}

QVector<MessageStore::MessageTombstone> MessageStore::pendingTombstones() const
{
    return m_pendingTombstones;
}

void MessageStore::clearTombstones(const QStringList &ids)
{
    if (ids.isEmpty())
        return;
    QVector<MessageTombstone> kept;
    for (const MessageTombstone &t : m_pendingTombstones) {
        if (!ids.contains(t.id))
            kept << t;
    }
    m_pendingTombstones = kept;
}

void MessageStore::notifyRemoteChangesApplied()
{
    // 一批远端消息已经落地完了——见头文件里的说明，applyRemoteMessage()
    // 有意不逐条发信号，统一在这里补一次。
    emit messagesChanged();
}

bool MessageStore::applyRemoteMessage(const Message &remote, bool deleted)
{
    Message *local = findById(remote.id);
    if (local && local->updatedAt >= remote.updatedAt)
        return false;

    if (deleted) {
        if (local) {
            for (int i = 0; i < m_messages.size(); ++i) {
                if (m_messages[i].id == remote.id) {
                    m_messages.remove(i);
                    break;
                }
            }
        }
        clearTombstones({remote.id});
        return true;
    }

    Message m = remote;
    m.synced = true;
    if (local)
        *local = m;
    else
        m_messages << m;
    return true;
}

void MessageStore::markMessageSynced(const QString &id, qint64 remoteUpdatedAt)
{
    if (Message *m = findById(id)) {
        m->synced = true;
        m->updatedAt = remoteUpdatedAt;
    }
}
