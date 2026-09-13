#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class SyncClient;

// 协助的 REST 封装（/api/assist/...，服务端见 server/assist/api.py）。
//
// 薄薄一层：路径拼装 + 把 SyncClient::apiPost/apiGet 的结果转出去。**不在这里
// 做重试/状态机**——那些是上层的事（邀请流程在 AssistInviteController、
// 数据通道在 AssistHost/AssistViewerSession）。
//
// 服务端返回的字段直接用 QJsonObject 传出去，不再定义一套 C++ 结构体：这些
// 对象生命周期很短（发一条邀请、拿到回应就完事），而且字段还会随服务端演进。
class AssistApi : public QObject
{
    Q_OBJECT

public:
    // ok=false 时 payload 无意义、error 是给用户看的中文原因。
    using JsonCallback = std::function<void(bool ok, const QJsonObject &payload, const QString &error)>;

    explicit AssistApi(SyncClient *sync, QObject *parent = nullptr);

    // 我自己的协助偏好（含"是否允许他人协助我"，默认 false）。
    void fetchPreferences(JsonCallback callback);
    void updatePreferences(const QJsonObject &preferences, JsonCallback callback);

    // 主人发起邀请。
    //
    // **优先用 helperUserId**（服务端 user 的整数 id）：客户端手里的团队成员
    // 就是靠这个 id 定位的（membership 只存 user id；邮箱在对方被解析成真实
    // 用户之后服务端会清掉 invite_email，见 core/syncclient.cpp 里那段注释）。
    // helperEmail 是兼底：从消息/审计里拿到的邮箱、或者对方还没被解析成用户
    // 的待接受成员，只能用邮箱。两个都空的话服务端会回 helper_not_found。
    void requestAssist(const QString &teamServerId, int helperUserId, const QString &helperEmail,
                        const QString &scope, const QStringList &targetLabels,
                        const QStringList &targetKinds, bool recording, JsonCallback callback);
    // 协助方看"待我处理的邀请"（WS 掉线时的兜底）。
    void fetchIncoming(JsonCallback callback);
    // 协助方接受；成功时 payload 里有 ws_token。重连时需要重新调一次拿新 token。
    void accept(const QString &sessionId, JsonCallback callback);
    void decline(const QString &sessionId, JsonCallback callback);

    // 主人：改权限（view/control）、移交控制权（owner/helper）。
    void setScope(const QString &sessionId, const QString &scope, JsonCallback callback);
    void setControlHolder(const QString &sessionId, const QString &holder, JsonCallback callback);

    // 任一端结束。幂等，重复调用安全。
    void end(const QString &sessionId, const QString &reason, JsonCallback callback);

    // 换一个 WS token（**两端都用**）：主人侧是拿到对方已接受的通知之后连上来，
    // 协助侧是重连时重新换。payload 里带 ws_token 与 role。
    void fetchSessionToken(const QString &sessionId, JsonCallback callback);

    // 历史/审计。sinceIso 为空表示全量（量不大，v1 不做增量分页）。
    void fetchSessions(const QString &sinceIso, const QString &role, JsonCallback callback);
    // 某条会话的审计流水（事件列表）。
    void fetchEvents(const QString &sessionId, JsonCallback callback);

    // 从服务端返回的会话 JSON 里取 id / 当前状态，省得各调用点各写一遍字符串键。
    static QString sessionIdOf(const QJsonObject &session);
    static QString sessionStringOf(const QJsonObject &session, const QString &key);

private:
    SyncClient *m_sync = nullptr;
};
