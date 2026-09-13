#include "assist/assistapi.h"

#include <QJsonArray>
#include <QUrl>

#include "core/syncclient.h"

AssistApi::AssistApi(SyncClient *sync, QObject *parent) : QObject(parent), m_sync(sync) {}

QString AssistApi::sessionIdOf(const QJsonObject &session)
{
    return session.value(QStringLiteral("id")).toString();
}

QString AssistApi::sessionStringOf(const QJsonObject &session, const QString &key)
{
    return session.value(key).toString();
}

void AssistApi::fetchPreferences(JsonCallback callback)
{
    m_sync->apiGet(QStringLiteral("/api/assist/preferences/"), std::move(callback));
}

void AssistApi::updatePreferences(const QJsonObject &preferences, JsonCallback callback)
{
    // 服务端的 AssistPreferenceView 只实现了 GET/PATCH，而 SyncClient::apiPost()
    // 发的是 POST——这里直接用 PATCH 的话要在 SyncClient 上再开一个口子，为这
    // 一个接口不值当，所以服务端那边也接受 POST（见 api.py 里的说明）。
    m_sync->apiPost(QStringLiteral("/api/assist/preferences/"), preferences, std::move(callback));
}

void AssistApi::requestAssist(const QString &teamServerId, int helperUserId, const QString &helperEmail,
                              const QString &scope, const QStringList &targetLabels,
                              const QStringList &targetKinds, bool recording, JsonCallback callback)
{
    QJsonObject body;
    body[QStringLiteral("team")] = teamServerId;
    // 两个都带上：服务端优先看 "helper"（id），拿不到退到邮箱。客户端这一层
    // 不替服务端决定"哪个更权威"，它自己有两个字段就都给它（见 api.py 的
    // AssistRequestView：body.get("helper") 优先）。
    if (helperUserId > 0)
        body[QStringLiteral("helper")] = helperUserId;
    if (!helperEmail.isEmpty())
        body[QStringLiteral("helper_email")] = helperEmail;
    body[QStringLiteral("requested_scope")] = scope;
    body[QStringLiteral("recording")] = recording;
    body[QStringLiteral("target_labels")] = QJsonArray::fromStringList(targetLabels);
    body[QStringLiteral("target_kinds")] = QJsonArray::fromStringList(targetKinds);
    m_sync->apiPost(QStringLiteral("/api/assist/requests/"), body, std::move(callback));
}

void AssistApi::fetchIncoming(JsonCallback callback)
{
    m_sync->apiGet(QStringLiteral("/api/assist/requests/incoming/"), std::move(callback));
}

void AssistApi::accept(const QString &sessionId, JsonCallback callback)
{
    m_sync->apiPost(QStringLiteral("/api/assist/requests/%1/accept/").arg(sessionId), QJsonObject(),
                    std::move(callback));
}

void AssistApi::decline(const QString &sessionId, JsonCallback callback)
{
    m_sync->apiPost(QStringLiteral("/api/assist/requests/%1/decline/").arg(sessionId), QJsonObject(),
                    std::move(callback));
}

void AssistApi::setScope(const QString &sessionId, const QString &scope, JsonCallback callback)
{
    QJsonObject body;
    body[QStringLiteral("scope")] = scope;
    m_sync->apiPost(QStringLiteral("/api/assist/sessions/%1/scope/").arg(sessionId), body,
                    std::move(callback));
}

void AssistApi::setControlHolder(const QString &sessionId, const QString &holder, JsonCallback callback)
{
    QJsonObject body;
    body[QStringLiteral("holder")] = holder;
    m_sync->apiPost(QStringLiteral("/api/assist/sessions/%1/control/").arg(sessionId), body,
                    std::move(callback));
}

void AssistApi::end(const QString &sessionId, const QString &reason, JsonCallback callback)
{
    QJsonObject body;
    body[QStringLiteral("reason")] = reason;
    m_sync->apiPost(QStringLiteral("/api/assist/sessions/%1/end/").arg(sessionId), body,
                    std::move(callback));
}

void AssistApi::fetchSessionToken(const QString &sessionId, JsonCallback callback)
{
    m_sync->apiPost(QStringLiteral("/api/assist/sessions/%1/token/").arg(sessionId), QJsonObject(),
                    std::move(callback));
}

void AssistApi::fetchSessions(const QString &sinceIso, const QString &role, JsonCallback callback)
{
    QString path = QStringLiteral("/api/assist/sessions/");
    QStringList query;
    if (!sinceIso.isEmpty())
        query << QStringLiteral("since=") + QString::fromUtf8(QUrl::toPercentEncoding(sinceIso));
    if (!role.isEmpty())
        query << QStringLiteral("role=") + QString::fromUtf8(QUrl::toPercentEncoding(role));
    if (!query.isEmpty())
        path += QStringLiteral("?") + query.join(QLatin1Char('&'));
    m_sync->apiGet(path, std::move(callback));
}

void AssistApi::fetchEvents(const QString &sessionId, JsonCallback callback)
{
    const QString path = QStringLiteral("/api/assist/sessions/?events=1&session=") +
                         QString::fromUtf8(QUrl::toPercentEncoding(sessionId));
    m_sync->apiGet(path, std::move(callback));
}
