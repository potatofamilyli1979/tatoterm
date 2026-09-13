// 邀请推送这条路的端到端验证：账号级通知口（/ws/notify/）+ REST 兜底。
//
// 为什么单独测它：UI 上"发起/接受协助"整套都是压在它上面的，而这条路以前**从没
// 被跑过**——`NotifyConsumer` 只做过 Django 侧的 consumer 测试，客户端
// `AssistClient(Mode::Notify)` 与它之间没人验证过。等界面写完再发现它不通，就得
// 在"对话框点了没反应"和"网络层不通"之间反复猜。
//
// 覆盖：
//   1. 通知口认证（JWT access token 走第一条消息）
//   2. 主人发起邀请 → 协助方的通知口**秒收到** assist-request（不靠轮询）
//   3. 同一份邀请在 REST `/requests/incoming/` 里也在（WS 掉线时的兜底）
//
// 用法：notify_e2e <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QTimer>
#include <cstdio>
#include <functional>

#include "assist/assistapi.h"
#include "assist/assistclient.h"
#include "assist/assistinvitecontroller.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++g_failures;
}

static bool waitFor(const std::function<bool()> &predicate, int timeoutMs, const QString &what)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    const bool ok = predicate();
    check(ok, ok ? what : what + QStringLiteral("（等了 %1 ms 还是没发生）").arg(timeoutMs));
    return ok;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    // 本机系统代理会被 Qt 当成应用代理，它没在跑时所有请求都是"连接被拒绝"——见
    // tools/assist-tests/README.md。
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    if (argc < 6) {
        printf("用法: %s <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>\n", argv[0]);
        return 2;
    }
    const QString serverUrl = QString::fromLocal8Bit(argv[1]);
    const QString teamId = QString::fromLocal8Bit(argv[2]);
    const QString ownerEmail = QString::fromLocal8Bit(argv[3]);
    const QString helperEmail = QString::fromLocal8Bit(argv[4]);
    const QString password = QString::fromLocal8Bit(argv[5]);

    ProfileStore ownerStore;
    ProfileStore helperStore;
    ownerStore.open(QStringLiteral("/tmp/assist_e2e_owner.sqlite"));
    helperStore.open(QStringLiteral("/tmp/assist_e2e_helper.sqlite"));
    CredentialStore ownerCredentials;
    CredentialStore helperCredentials;
    SyncClient ownerSync(&ownerStore, &ownerCredentials);
    SyncClient helperSync(&helperStore, &helperCredentials);
    ownerSync.setServerBaseUrl(serverUrl);
    helperSync.setServerBaseUrl(serverUrl);

    bool ownerLoggedIn = false;
    bool helperLoggedIn = false;
    QString loginError;
    QObject::connect(&ownerSync, &SyncClient::loginFinished, &app, [&](bool ok, const QString &error) {
        ownerLoggedIn = ok;
        if (!ok)
            loginError = error;
    });
    QObject::connect(&helperSync, &SyncClient::loginFinished, &app, [&](bool ok, const QString &error) {
        helperLoggedIn = ok;
        if (!ok)
            loginError = error;
    });
    ownerSync.login(ownerEmail, password);
    helperSync.login(helperEmail, password);
    if (!waitFor([&]() { return ownerLoggedIn && helperLoggedIn; }, 20000, "两端登录（走真实 REST）")) {
        printf("  %s\n", qPrintable(loginError));
        return 1;
    }

    // ── 协助方的通知口 ──
    // 凭据是 JWT access token，而且**每次重连都要重新取**（会过期）——所以走的
    // 是 SyncClient::withAccessToken()，跟真实客户端里那条路完全一样。
    AssistClient notify(&app);
    notify.setServerBaseUrl(serverUrl);
    notify.setTokenFetcher([&helperSync](std::function<void(const QString &)> onToken,
                                         std::function<void(const QString &)> onError) {
        helperSync.withAccessToken(onToken, onError);
    });
    bool notifyReady = false;
    QString notifyError;
    QString invitedSessionId;
    QJsonObject invitedSession;
    QObject::connect(&notify, &AssistClient::connectedOk, &app, [&](const QJsonObject &message) {
        notifyReady = message.value(QStringLiteral("t")).toString() == QStringLiteral("auth-ok");
    });
    QObject::connect(&notify, &AssistClient::controlMessage, &app, [&](const QJsonObject &message) {
        if (message.value(QStringLiteral("t")).toString() != QLatin1String("assist-request"))
            return;
        invitedSession = message.value(QStringLiteral("session")).toObject();
        invitedSessionId = AssistApi::sessionIdOf(invitedSession);
        printf("  通知口收到邀请：%s / 共享 %s / 权限 %s\n", qPrintable(invitedSessionId),
               qPrintable(invitedSession.value(QStringLiteral("target_labels")).toArray().isEmpty()
                              ? QStringLiteral("(未标注)")
                              : invitedSession.value(QStringLiteral("target_labels")).toArray().at(0).toString()),
               qPrintable(invitedSession.value(QStringLiteral("requested_scope")).toString()));
    });
    QObject::connect(&notify, &AssistClient::errorOccurred, &app,
                     [&](const QString &message) { notifyError = message; });
    notify.start(AssistClient::Mode::Notify);
    waitFor([&]() { return notifyReady || !notifyError.isEmpty(); }, 15000, "通知口认证通过（auth-ok）");
    if (!notifyReady) {
        printf("  错误：%s\n", qPrintable(notifyError));
        return 1;
    }

    // ── 主人发起邀请 ──
    AssistApi ownerApi(&ownerSync);
    QString sessionId;
    QString inviteError;
    ownerApi.requestAssist(
        teamId, 0, helperEmail, QStringLiteral("view"), QStringList{QStringLiteral("主人的终端")},
        QStringList{QStringLiteral("terminal")}, false,
        [&](bool ok, const QJsonObject &payload, const QString &error) {
            if (ok)
                sessionId = AssistApi::sessionIdOf(payload);
            else
                inviteError = error;
        });
    if (!waitFor([&]() { return !sessionId.isEmpty() || !inviteError.isEmpty(); }, 20000, "主人发起邀请")) {
        return 1;
    }
    if (!inviteError.isEmpty()) {
        check(false, QStringLiteral("邀请成功：%1").arg(inviteError));
        return 1;
    }

    // 邀请靠**推送**到达，不是轮询——这里只等 WS，不调任何 REST。
    waitFor([&]() { return !invitedSessionId.isEmpty(); }, 15000,
            "协助方的通知口秒收到 assist-request（推送）");
    check(invitedSessionId == sessionId,
          QStringLiteral("推过来的就是刚发起那条会话（%1）").arg(sessionId));
    check(invitedSession.value(QStringLiteral("requested_scope")).toString() == QStringLiteral("view"),
          "会话数据里带着权限（view）与共享内容标注");

    // ── REST 兜底：WS 掉线时消息中心/邀请列表还能拿到同一条 ──
    AssistApi helperApi(&helperSync);
    QJsonArray incoming;
    bool incomingOk = false;
    helperApi.fetchIncoming([&](bool ok, const QJsonObject &payload, const QString &error) {
        if (ok) {
            incomingOk = true;
            incoming = payload.value(QStringLiteral("sessions")).toArray();
        } else {
            printf("  fetchIncoming 失败：%s\n", qPrintable(error));
        }
    });
    waitFor([&]() { return incomingOk; }, 15000, "REST 拉到待处理邀请");
    bool found = false;
    for (const QJsonValue &value : incoming) {
        if (AssistApi::sessionIdOf(value.toObject()) == sessionId)
            found = true;
    }
    check(found, "待处理邀请列表里有这一条（WS 掉线时的兜底路径）");

    // 收尾：把这条邀请拒掉，别让它躺在服务端（下一轮测试的 setup 也会清，
    // 但测试自己收拾干净更省事）。
    bool declined = false;
    helperApi.decline(sessionId, [&](bool ok, const QJsonObject &, const QString &) { declined = ok; });
    waitFor([&]() { return declined; }, 15000, "协助方拒绝（清理掉这条邀请）");
    notify.stop();

    // ── "对方当时不在线"的邀请：连上通知口时必须补拉 ──
    // 推送只发给"发出去那一刻在线"的通知口，离线就丢（服务端只落一条消息中心的
    // 消息）。所以只靠推送的话，主人给一个没开客户端的同事发邀请，同事后来打开
    // 客户端什么都不会发生——邀请永远送不到他面前。这里就是模拟这个顺序：
    // 通知口先断掉 → 主人再发一条 → 通知口重新连上 → 必须自己把它拉出来。
    const QString helperEmailArg = helperEmail;
    notify.stop();
    invitedSessionId.clear();
    QString offlineInviteId;
    QString offlineInviteError;
    ownerApi.requestAssist(
        teamId, 0, helperEmailArg, QStringLiteral("view"), QStringList{QStringLiteral("离线邀请")},
        QStringList{QStringLiteral("terminal")}, false,
        [&](bool ok, const QJsonObject &payload, const QString &error) {
            if (ok)
                offlineInviteId = AssistApi::sessionIdOf(payload);
            else
                offlineInviteError = error;
        });
    if (!waitFor([&]() { return !offlineInviteId.isEmpty() || !offlineInviteError.isEmpty(); }, 20000,
                 "协助方**不在线**时主人也能发出邀请（落到服务端 + 消息中心）")) {
        return 1;
    }
    if (offlineInviteId.isEmpty()) {
        check(false, QStringLiteral("离线邀请发出：%1").arg(offlineInviteError));
        return 1;
    }
    // 重新连上（就是用户重新打开客户端那个场景）。
    //
    // **这一段必须用 AssistInviteController**（真实客户端里就是它拿的通知口）；
    // 上面那一段用的是裸的 AssistClient，它没有"连上就补拉"这个行为——第一版
    // 这里就是拿裸客户端去等，等不到还以为是补拉没生效。
    AssistInviteController controller(&helperSync);
    QString pulledOfflineInviteId;
    QObject::connect(&controller, &AssistInviteController::inviteReceived, &app,
                     [&](const QJsonObject &session) {
                         if (AssistApi::sessionIdOf(session) == offlineInviteId)
                             pulledOfflineInviteId = offlineInviteId;
                     });
    controller.setEnabled(true);
    const bool pulled = waitFor([&]() { return pulledOfflineInviteId == offlineInviteId; }, 25000,
                                "通知口重新连上之后，把离线期间收到的邀请补拉了回来");
    controller.setEnabled(false);
    if (pulled) {
        bool declined2 = false;
        helperApi.decline(offlineInviteId, [&](bool ok, const QJsonObject &, const QString &) { declined2 = ok; });
        waitFor([&]() { return declined2; }, 15000, "清理掉这条离线邀请");
    }
    notify.stop();

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
