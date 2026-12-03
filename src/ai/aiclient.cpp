#include "ai/aiclient.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QUrl>

#include "core/credentialstore.h"

bool AiConfig::isComplete() const
{
    return !baseUrl.trimmed().isEmpty() && !model.trimmed().isEmpty() && !apiKey.isEmpty();
}

QString AiConfig::endpoint() const
{
    QString base = baseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    if (base.endsWith(QLatin1String("/chat/completions")))
        return base;
    return base + QStringLiteral("/chat/completions");
}

QString aiconfig::apiKeyRef()
{
    return QStringLiteral("tatoterm-ai-api-key");
}

AiConfig aiconfig::load(CredentialStore *credentials)
{
    QSettings settings;
    AiConfig config;
    config.baseUrl = settings.value(QStringLiteral("ai/baseUrl")).toString();
    config.model = settings.value(QStringLiteral("ai/model")).toString();
    if (credentials != nullptr)
        config.apiKey = credentials->loadSync(apiKeyRef());
    return config;
}

void aiconfig::saveEndpoint(const AiConfig &config)
{
    QSettings settings;
    settings.setValue(QStringLiteral("ai/baseUrl"), config.baseUrl.trimmed());
    settings.setValue(QStringLiteral("ai/model"), config.model.trimmed());
}

AiClient::AiClient(QObject *parent) : QObject(parent)
{
    // 不跟随系统代理？跟随——用户很可能在代理后面访问境外服务，Qt 默认会用
    // 系统代理解析（QNetworkProxyFactory），这里保持默认行为。
}

void AiClient::send(const AiConfig &config, const QJsonArray &messages)
{
    abort();
    m_buffer.clear();
    m_sawDone = false;
    m_reported = false;

    QJsonObject payload;
    payload.insert(QStringLiteral("model"), config.model);
    payload.insert(QStringLiteral("messages"), messages);
    payload.insert(QStringLiteral("stream"), true);
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    QNetworkRequest request{QUrl(config.endpoint())};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "text/event-stream");
    request.setRawHeader("Authorization", "Bearer " + config.apiKey.toUtf8());
    // 流式响应在最后一帧之前不会有 finished；这个超时是"多久没有数据"的
    // 兜底，避免网络断了 UI 一直转圈。
    request.setTransferTimeout(120000);

    m_reply = m_nam.post(request, body);
    connect(m_reply, &QNetworkReply::readyRead, this, &AiClient::handleReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &AiClient::handleReplyFinished);
}

void AiClient::abort()
{
    if (m_reply == nullptr)
        return;
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    m_buffer.clear();
}

void AiClient::handleReadyRead()
{
    if (m_reply == nullptr)
        return;
    m_buffer.append(m_reply->readAll());

    while (true) {
        const int newline = m_buffer.indexOf('\n');
        if (newline < 0)
            break;
        QByteArray line = m_buffer.left(newline);
        m_buffer.remove(0, newline + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        processLine(line);
    }
}

void AiClient::processLine(const QByteArray &line)
{
    if (!line.startsWith("data:"))
        return; // 空行、注释行（": keep-alive"）、event: 之类都忽略
    QByteArray payload = line.mid(5).trimmed();
    if (payload == "[DONE]") {
        m_sawDone = true;
        return;
    }
    if (payload.isEmpty())
        return;

    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject())
        return;
    const QJsonObject object = doc.object();

    // 有些兼容实现把错误塞在流里发回来。
    if (object.contains(QStringLiteral("error"))) {
        const QJsonObject error = object.value(QStringLiteral("error")).toObject();
        const QString message = error.value(QStringLiteral("message")).toString();
        reportFailure(message.isEmpty() ? tr("AI 服务返回了错误") : message);
        return;
    }

    const QJsonArray choices = object.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty())
        return;
    const QJsonObject choice = choices.first().toObject();
    const QJsonObject delta = choice.value(QStringLiteral("delta")).toObject();
    const QString content = delta.value(QStringLiteral("content")).toString();
    if (!content.isEmpty())
        emit this->delta(content);
}

void AiClient::handleReplyFinished()
{
    if (m_reply == nullptr)
        return;
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;

    const QByteArray rest = reply->readAll();
    if (!rest.isEmpty())
        m_buffer.append(rest);
    while (true) {
        const int newline = m_buffer.indexOf('\n');
        if (newline < 0)
            break;
        QByteArray line = m_buffer.left(newline);
        m_buffer.remove(0, newline + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        processLine(line);
    }

    if (!m_reported && reply->error() != QNetworkReply::NoError) {
        // 非 2xx 时服务端通常把 JSON 错误放在 body 里，比 Qt 的 "Internal
        // Server Error" 有用；这里把两边都带上。
        QString detail = QString::fromUtf8(reply->readAll()).trimmed();
        if (detail.size() > 400)
            detail = detail.left(400) + QStringLiteral("…");
        const QString message = detail.isEmpty() ? reply->errorString()
                                                  : QStringLiteral("%1（%2）").arg(reply->errorString(), detail);
        reportFailure(message);
    }
    reply->deleteLater();
    if (!m_reported) {
        m_reported = true;
        emit finished();
    }
}

void AiClient::reportFailure(const QString &message)
{
    if (m_reported)
        return;
    m_reported = true;
    abort();
    emit failed(message);
}
