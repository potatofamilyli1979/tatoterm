// AI 生成部署计划的网络链路（P1-7）：AiClient 的 SSE 流 → 拼出 JSON →
// parseAiDeployPlan()。用本地假服务端，不联网、不需要 key。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/deploy_ai_stream.cpp /tmp/deploy_ai_stream
//   QT_QPA_PLATFORM=offscreen /tmp/deploy_ai_stream
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <cstdio>

#include "ai/aiclient.h"
#include "core/deployai.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

QByteArray sseChunk(const QString &content)
{
    QJsonObject delta;
    delta.insert(QStringLiteral("content"), content);
    QJsonObject choice;
    choice.insert(QStringLiteral("delta"), delta);
    QJsonArray choices;
    choices.append(choice);
    QJsonObject frame;
    frame.insert(QStringLiteral("choices"), choices);
    return "data: " + QJsonDocument(frame).toJson(QJsonDocument::Compact) + "\r\n\r\n";
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        std::printf("[失败] 本地假服务端起不来\n");
        return 1;
    }
    const QString planJson = QString::fromUtf8(
        QJsonDocument(DeployPlan::sample().toJson()).toJson(QJsonDocument::Compact));
    QTcpSocket *peer = nullptr;
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&]() {
        peer = server.nextPendingConnection();
        QObject::connect(peer, &QTcpSocket::readyRead, &app, [&, peer]() {
            static QByteArray request;
            request += peer->readAll();
            if (!request.contains("\r\n\r\n"))
                return;
            // 请求体读完即可回复；测试不关心 body 内容，只看响应。
            const int headerEnd = request.indexOf("\r\n\r\n");
            const QByteArray headers = request.left(headerEnd);
            int contentLength = 0;
            for (const QByteArray &line : headers.split('\n')) {
                if (line.toLower().startsWith("content-length:"))
                    contentLength = line.mid(15).trimmed().toInt();
            }
            if (request.size() < headerEnd + 4 + contentLength)
                return;
            QByteArray body = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                              "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
            body += sseChunk(QStringLiteral("```json\n"));
            body += sseChunk(planJson);
            body += sseChunk(QStringLiteral("\n```"));
            body += "data: [DONE]\r\n\r\n";
            peer->write(body);
            peer->disconnectFromHost();
        });
    });

    AiConfig config;
    config.baseUrl = QStringLiteral("http://127.0.0.1:%1/v1").arg(server.serverPort());
    config.model = QStringLiteral("fake-model");
    config.apiKey = QStringLiteral("test-key");
    check(config.isComplete(), QStringLiteral("AiConfig 完整"));
    check(config.endpoint().endsWith(QStringLiteral("/v1/chat/completions")),
          QStringLiteral("endpoint 拼接正确"), config.endpoint());

    AiClient client;
    QString collected;
    bool done = false;
    QString failure;
    QObject::connect(&client, &AiClient::delta, &app, [&](const QString &text) { collected += text; });
    QObject::connect(&client, &AiClient::finished, &app, [&]() { done = true; });
    QObject::connect(&client, &AiClient::failed, &app, [&](const QString &message) {
        failure = message;
        done = true;
    });

    QJsonArray messages;
    messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("system")},
                                {QStringLiteral("content"), deployAiSystemPrompt()}});
    messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                                {QStringLiteral("content"), deployAiUserPrompt(QStringLiteral("demo"), QString())}});
    client.send(config, messages);

    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    check(done, QStringLiteral("请求在 5 秒内结束"));
    check(failure.isEmpty(), QStringLiteral("没有失败"), failure);
    check(!collected.isEmpty(), QStringLiteral("收到流式内容"), collected);

    const DeployAiParseResult result = parseAiDeployPlan(collected);
    check(result.ok && result.plan.steps.size() == DeployPlan::sample().steps.size(),
          QStringLiteral("流式拼出的 JSON 校验通过"), result.error);

    server.close();
    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
