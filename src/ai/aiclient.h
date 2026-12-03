#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply> // QPointer<QNetworkReply> 需要完整类型（macOS/clang 强制）
#include <QObject>
#include <QPointer>
#include <QString>

class CredentialStore;
class QNetworkReply;

// AI 服务的连接配置。**没有默认值**：用户在 设置 › AI 助手 里填了什么就是
// 什么，没填就视为未配置（界面提示去设置，不发请求）。这也是产品决定——
// 不替用户选服务商，也不内置任何 key。
struct AiConfig
{
    QString baseUrl; // OpenAI 兼容的接口根地址，例如 https://api.deepseek.com/v1
    QString model;   // 例如 deepseek-chat
    QString apiKey;

    bool isComplete() const;
    // baseUrl 去掉末尾 '/' + "/chat/completions"；已经是完整端点时原样用。
    QString endpoint() const;
};

namespace aiconfig
{
// 系统密钥链里的固定条目名。API key 不进 QSettings、不进同步。
QString apiKeyRef();
// 读 QSettings + 密钥链。credentials 为空时 apiKey 为空（视为未配置）。
AiConfig load(CredentialStore *credentials);
// 只保存非敏感的接口地址/模型；key 由调用方写 CredentialStore。
void saveEndpoint(const AiConfig &config);
} // namespace aiconfig

// OpenAI 兼容 chat completions 的流式客户端（SSE）。一次只跑一个请求——
// UI 上"发送/停止"是单按钮，不需要并发。
class AiClient : public QObject
{
    Q_OBJECT

public:
    explicit AiClient(QObject *parent = nullptr);

    void send(const AiConfig &config, const QJsonArray &messages);
    void abort();
    bool isStreaming() const { return m_reply != nullptr; }

signals:
    void delta(const QString &text);
    void finished();
    void failed(const QString &message);

private:
    void handleReadyRead();
    void handleReplyFinished();
    void processLine(const QByteArray &line);
    void reportFailure(const QString &message);

    QNetworkAccessManager m_nam;
    QPointer<QNetworkReply> m_reply;
    QByteArray m_buffer;
    bool m_sawDone = false;
    bool m_reported = false;
};
