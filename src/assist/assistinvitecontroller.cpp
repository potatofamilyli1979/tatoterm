#include "assist/assistinvitecontroller.h"

#include <QJsonArray>
#include <QJsonObject>

#include "assist/assistapi.h"
#include "assist/assistclient.h"
#include "assist/assistprotocol.h"
#include "core/syncclient.h"

AssistInviteController::AssistInviteController(SyncClient *sync, QObject *parent)
    : QObject(parent), m_sync(sync)
{
    m_client = new AssistClient(this);
    m_api = new AssistApi(sync, this);
    // 凭据用 JWT access token，而且**每次重连都要重新取**：access token 有
    // 有效期，缓存下来迟早会拿着一个过期的去认证，表现是"刚连上就被踢"。
    // withAccessToken() 会在必要时先用 refresh token 换一个新的。
    m_client->setTokenFetcher([this](std::function<void(const QString &)> onToken,
                                      std::function<void(const QString &)> onError) {
        if (m_sync == nullptr) {
            onError(tr("协助功能没有配置凭据获取方式"));
            return;
        }
        m_sync->withAccessToken(onToken, onError);
    });

    connect(m_client, &AssistClient::controlMessage, this, [this](const QJsonObject &message) {
        const QString kind = message.value(QStringLiteral("t")).toString();
        if (kind == QLatin1String(assistproto::msg::kAssistRequest)) {
            emit inviteReceived(message.value(QStringLiteral("session")).toObject());
            return;
        }
        if (kind == QLatin1String(assistproto::msg::kAssistAccepted)) {
            emit inviteAccepted(message.value(QStringLiteral("session")).toObject());
            return;
        }
        if (kind == QLatin1String(assistproto::msg::kAssistDeclined)) {
            emit inviteDeclined(message.value(QStringLiteral("session_id")).toString());
            return;
        }
    });
    // 通知口掉线**不打扰用户**：它只影响"秒收到邀请"，邀请本身在服务端还有一条
    // 落库的消息（消息中心是拉取式的，见设计 §13），功能不会真的丢。这里故意
    // 不接 errorOccurred，免得网络一抖就弹一个对话框出来。
    connect(m_client, &AssistClient::connectedOk, this, [this](const QJsonObject &message) {
        if (message.value(QStringLiteral("t")).toString() == QLatin1String(assistproto::msg::kAuthOk))
            pullPendingInvites();
    });
}

void AssistInviteController::pullPendingInvites()
{
    // **邀请只推给"发出去那一刻在线"的通知口**（服务端那侧离线就丢，只落一条
    // 消息中心的消息，见设计 §13）。只靠推送的话：主人给一个没开客户端的同事发
    // 邀请，同事后来打开客户端——什么都不会发生，邀请永远送到不了他面前。
    // 所以每次连上通知口都补拉一次待处理邀请（服务端按"还在 requested 且没过期"
    // 过滤，拉到的都是真需要处理的）。
    //
    // 重复不是问题：推送和补拉可能撞到一起（连上瞬间正好有邀请），上游
    // (SessionWindow::handleAssistInviteReceived)按会话 id 去重。
    if (m_api == nullptr)
        return;
    m_api->fetchIncoming([this](bool ok, const QJsonObject &payload, const QString &) {
        if (!ok)
            return; // 拉不到就算了：通知口本身是"尽快知道"的优化，不是关键路径
        const QJsonArray sessions = payload.value(QStringLiteral("sessions")).toArray();
        for (const QJsonValue &value : sessions)
            emit inviteReceived(value.toObject());
    });
}

void AssistInviteController::setEnabled(bool enabled)
{
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    if (m_enabled)
        m_client->start(AssistClient::Mode::Notify);
    else
        m_client->stop();
}
