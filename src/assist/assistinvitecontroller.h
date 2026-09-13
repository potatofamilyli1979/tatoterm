#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

class AssistApi;
class AssistClient;
class SyncClient;

// 协助邀请的"通知口"（/ws/notify/）：登录期间常连着，用来秒收"有人请你协助"
// 这类账号级事件（设计 §6.1、§13）。
//
// 为什么要单独一个类：这条连接跟会话数据口不是一回事——凭据是 JWT access token
// （会话口是短时 assist token）、生命周期跟登录状态绑（登出就该断）、而且它为
// **所有**会话服务（会话口是一条会话一条）。混进 AssistHost/AssistViewerSession
// 里会变成两边各连一条通知口、收到的事件还得互相转发。
//
// 它只负责"收到事件并分出来"，**不弹窗口、不改任何状态**：弹什么窗口、要不要
// 接着调 REST，都是 SessionWindow 的事（见 §6.2 那条"状态变更不走 WS"）。
class AssistInviteController : public QObject
{
    Q_OBJECT

public:
    explicit AssistInviteController(SyncClient *sync, QObject *parent = nullptr);

    // 登录状态变化时调用（SessionWindow 接 SyncClient::loginFinished/
    // logoutFinished）。**未登录时不连**：通知口要 JWT，连上去也认证不过，
    // 只会白跑一轮重连退避。
    void setEnabled(bool enabled);
    bool isEnabled() const { return m_enabled; }

signals:
    // 有人请我协助（session 是服务端推送的 AssistSession 序列化结果）。
    void inviteReceived(const QJsonObject &session);
    // 我发起的邀请被对方接受了。
    void inviteAccepted(const QJsonObject &session);
    // 我发起的邀请被对方拒绝了。
    void inviteDeclined(const QString &sessionId);

private:
    // 连上通知口之后补拉一次待处理邀请（见 .cpp 里的说明）。
    void pullPendingInvites();

    SyncClient *m_sync = nullptr;
    AssistApi *m_api = nullptr;
    AssistClient *m_client = nullptr;
    bool m_enabled = false;
};
