#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include "messages/messagemodels.h"

class TeamStore;
class SyncClient;

// 消息中心的本地存储——Phase 9 是纯内存模拟；Phase 8c 接了真实同步(内部仍然
// 是纯内存 QVector，没有落盘，跟 TeamStore 一样)。持有 TeamStore 指针是因为
// "接受邀请"/"同意申请"这两个动作要真的把人加进对应团队，不是消息中心自己
// 的状态。公开方法签名保持不变，UI 层(MessageRowWidget/MessageCenterDialog)
// 不需要任何改动。
//
// 见 messagemodels.h 的类注释：这一轮的服务端把每条 Message 的 recipient
// 强制成当前登录用户，没有"发一条消息给另一个人"的真实通道。团队邀请/申请
// 这类本该跨用户投递的通知因此没法通过真正的 Message 同步实现——
// ensureInviteMessage() 是这个缺口的客户端兜底：SyncClient 在应用完
// teams/memberships 的 pull 结果之后，对每一条"服务端确认属于我、状态还是
// pending_invite"的成员关系调用这个方法，在本地合成一条 Invite 消息，让
// 消息中心至少能展示"你被邀请加入了 XX 团队"这件事、并驱动
// acceptInvite()/declineInvite() 走原来的路径。合成的消息 id 是从
// membershipId 派生的确定性 UUID(QUuid::createUuidV5)，同一条 membership
// 只会合成一次，也允许它像其它消息一样正常 push/pull(反正是"发给自己"的
// 消息，服务端的强制 recipient=自己 规则对这种情况完全没有影响)。
// "申请加入"(Apply)没有对应的兜底——admin 要能看到别人的入组申请，前提是
// "别人申请加入"这件事本身有地方落地，但服务端的 push 权限规则不允许非
// 管理员创建自己的(哪怕是 pending 状态的) membership 行(见
// server/teams/api.py _push_memberships)，这个意图从一开始就没有被写进
// 服务端，没有数据可合成，这是这一轮服务端设计的已知限制，不是这里漏接。
class MessageStore : public QObject
{
    Q_OBJECT

public:
    explicit MessageStore(TeamStore *teamStore, QObject *parent = nullptr);

    QVector<Message> all() const;
    QVector<Message> byCategory(MessageCategory category) const;
    int unreadCount() const;

    // 某个团队还有多少条未处理的"申请加入"消息——TeamDetailPanel"待处理申请
    // N"条幅用这个。
    int pendingApplyCount(const QString &teamId) const;

    // ---- 变更操作：全部会 emit messagesChanged() ----
    void markRead(const QString &id);
    void markAllRead();
    void remove(const QString &id);
    void clearRead(); // 移除所有 read==true 的消息

    void acceptInvite(const QString &id);
    void declineInvite(const QString &id, const QString &reason = QString());
    void approveApply(const QString &id);
    void rejectApply(const QString &id, const QString &reason = QString());

    // 接上真实登录/同步——ConnectionManagerView 构造时调一次。
    void attachSyncClient(SyncClient *client);

    // 见类注释——SyncClient 应用完 teams pull payload 之后，对每一条属于
    // 当前用户、状态是 pending_invite 的成员关系调用一次。幂等。
    void ensureInviteMessage(const QString &teamId, const QString &teamName, const QString &membershipId);

    // ---- 账号同步(Phase 8c)专用，只有 core/syncclient.cpp 调这些 ----

    struct MessageTombstone
    {
        QString id;
        qint64 deletedAt = 0;
    };

    QVector<Message> messagesChangedSince(qint64 sinceMs) const;
    QVector<MessageTombstone> pendingTombstones() const;
    void clearTombstones(const QStringList &ids);

    // pull 落地，LWW，跟 KbDocumentStore::applyRemoteDocument()/
    // TeamStore::applyRemoteTeam() 同一个模式。
    bool applyRemoteMessage(const Message &remote, bool deleted);
    void markMessageSynced(const QString &id, qint64 remoteUpdatedAt);

    // 一批远端改动已经落地完了——SyncClient 在 applyTeamsPayload() 末尾调一次。
    // 跟 TeamStore::notifyRemoteChangesApplied() 同一个理由：applyRemoteMessage()
    // 不逐条 emit(一次 pull 可能上百条)，改由调用方在整批结束后补发一次。
    // 不补这一下的话，别人发来的消息在**已经打开的**消息中心里不会出现，
    // 左栏消息按钮的未读角标也不会变。
    void notifyRemoteChangesApplied();

signals:
    void messagesChanged();

private:
    Message *findById(const QString &id);
    void recordTombstoneIfSynced(const Message &message);

    TeamStore *m_teamStore = nullptr;
    SyncClient *m_syncClient = nullptr;
    QVector<Message> m_messages;
    QVector<MessageTombstone> m_pendingTombstones;
};
