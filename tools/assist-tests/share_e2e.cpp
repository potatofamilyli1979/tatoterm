// 远程协助**终端共享**的端到端测试：主人侧 AssistHost + 协助方 AssistViewerSession，
// 中间是真实的 Django/ASGI 服务端、真实 REST 与真实 WebSocket（两端各自一条 WS）。
//
// 覆盖的是"这一路上真正会坏的地方"：
//   * 主人屏幕上**协助方连上之前**就有的内容，能不能靠快照补过去（没有快照的话
//     协助方看到的是一片空白，这个功能就等于不能用）
//   * 两端网格是否一致——不一致就是换行位置错开，肉眼看半天看不出来
//   * 互斥控制权：协助方有/无控制权两种情况下，按键到底有没有进主人的 shell
//   * 主人被锁期间自己的键鼠有没有被丢掉（互斥模型下这是必须的，也很容易漏）
//   * 一端结束时另一端有没有收到，主人的本地输入门控有没有解开
//
// 用法（服务端要先起在 serverUrl 上）：
//   assist_share_e2e <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QNetworkProxyQuery>
#include <QTimer>
#include <cstdio>
#include <functional>

#include "assist/assistapi.h"
#include "assist/assisthost.h"
#include "assist/assistviewersession.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "terminal/experimental/termwidget.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++g_failures;
}

// 一边泵事件循环一边等条件成立：这个测试里所有东西（QWebSocket、pty 的
// QSocketNotifier、QNetworkReply）都需要事件循环转起来才会有进展，睡等是不行的。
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

// 只泵事件、不等条件：用来证明"某件事**没有**发生"（否定断言必须等一段时间）。
static void pumpFor(int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    // **把代理显式关掉**：这台机器的系统代理（127.0.0.1:7897，用户自己的代理
    // 客户端）会被 Qt 当成应用代理，一旦那个进程没在跑，QNAM 的每个请求都是
    // 一句"连接被拒绝"——看起来像"服务端没起"，实际是代理没起。测试不该依赖
    // 用户本机代理的运行状态。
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

    // SyncClient 要一个 ProfileStore + CredentialStore。**数据库指向临时文件**
    // ——不这么写的话它会打开真实那份 profiles 库，登录后的同步会把用户本机
    // 的连接配置推到测试服务器上。协助这套接口只用到 apiPost/apiGet，凭据库
    // 全程不参与（设计 §9.4 的硬性检查项就是“assist 目录里不许出现
    // CredentialStore”）。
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

    // 先把"到底在连谁"打出来：登录失败的最后一道防线是路径/代理不对，而不是
    // 服务端没起——这两种情况的报错都是一句"连接被拒绝"，不打印就只能猜。
    printf("服务器地址：%s\n", qPrintable(ownerSync.serverBaseUrl()));
    const QList<QNetworkProxy> proxies =
        QNetworkProxyFactory::systemProxyForQuery(QNetworkProxyQuery(QUrl(serverUrl)));
    for (const QNetworkProxy &proxy : proxies) {
        printf("系统代理：type=%d host=%s port=%d\n", int(proxy.type()), qPrintable(proxy.hostName()),
               proxy.port());
    }
    const QNetworkProxy appProxy = QNetworkProxy::applicationProxy();
    printf("应用代理：type=%d host=%s port=%d\n", int(appProxy.type()), qPrintable(appProxy.hostName()),
           appProxy.port());

    bool ownerLoggedIn = false;
    bool helperLoggedIn = false;
    QString ownerLoginError;
    QString helperLoginError;
    QObject::connect(&ownerSync, &SyncClient::loginFinished, &app, [&](bool ok, const QString &error) {
        ownerLoggedIn = ok;
        ownerLoginError = error;
    });
    QObject::connect(&helperSync, &SyncClient::loginFinished, &app, [&](bool ok, const QString &error) {
        helperLoggedIn = ok;
        helperLoginError = error;
    });
    ownerSync.login(ownerEmail, password);
    helperSync.login(helperEmail, password);
    if (!waitFor([&]() { return ownerLoggedIn && helperLoggedIn; }, 20000, "两端登录（走真实 REST）")) {
        printf("  主人: %s / 协助方: %s\n", qPrintable(ownerLoginError), qPrintable(helperLoginError));
        return 1;
    }

    // ── 主人先在自己的终端里打一段东西：协助方连上之后**只能靠快照**看到它 ──
    auto *ownerTerm = new TermWidget;
    if (!ownerTerm->start(QStringLiteral("/bin/bash"), QDir::homePath())) {
        check(false, "主人的本地 shell 能起来");
        return 1;
    }
    waitFor([&]() { return ownerTerm->debugScreenText().contains(QLatin1Char('$')); }, 10000,
            "主人的 shell 出现提示符");
    ownerTerm->sendInput(QByteArrayLiteral("echo OWNER-SCREEN-MARKER\r"));
    waitFor([&]() { return ownerTerm->debugScreenText().contains(QStringLiteral("OWNER-SCREEN-MARKER")); },
            10000, "主人终端上先打出一行标记（此时还没有协助方）");

    // ── 邀请 ──
    AssistApi ownerApi(&ownerSync);
    AssistApi helperApi(&helperSync);
    QString sessionId;
    QString inviteError;
    ownerApi.requestAssist(
        teamId, 0, helperEmail, QStringLiteral("control"), QStringList{QStringLiteral("主人的终端")},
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

    // ── 协助方接受 ──
    bool accepted = false;
    QString acceptError;
    QJsonObject sessionJson;
    helperApi.accept(sessionId, [&](bool ok, const QJsonObject &payload, const QString &error) {
        if (ok) {
            accepted = true;
            sessionJson = payload.value(QStringLiteral("session")).toObject();
        } else {
            acceptError = error;
        }
    });
    if (!waitFor([&]() { return accepted || !acceptError.isEmpty(); }, 20000, "协助方接受邀请")) {
        return 1;
    }
    if (!accepted) {
        check(false, QStringLiteral("接受成功：%1").arg(acceptError));
        return 1;
    }

    // ── 两端把会话跑起来 ──
    AssistHost host(&ownerSync);
    QString hostFinished;
    QObject::connect(&host, &AssistHost::finished, &app, [&](const QString &reason) { hostFinished = reason; });
    QObject::connect(&host, &AssistHost::errorOccurred, &app,
                     [&](const QString &message) { printf("  [主人侧错误] %s\n", qPrintable(message)); });
    host.setTerminal(ownerTerm);
    host.start(sessionId, QStringList{QStringLiteral("主人的终端")});

    AssistViewerSession::Info info;
    info.sessionId = sessionId;
    info.ownerName = QStringLiteral("端到端主人");
    info.scope = sessionJson.value(QStringLiteral("granted_scope")).toString(QStringLiteral("control"));
    info.holder = sessionJson.value(QStringLiteral("control_holder")).toString(QStringLiteral("owner"));
    info.targetLabels = QStringList{QStringLiteral("主人的终端")};
    auto *viewer = new AssistViewerSession(&helperSync, info);
    auto *helperTerm = viewer->findChild<TermWidget *>();
    if (helperTerm == nullptr) {
        check(false, "协助方的终端控件已经建好");
        return 1;
    }

    waitFor([&]() { return viewer->peerOnline(); }, 20000, "两端数据口都连上（服务端报到 both_online）");

    // ── 快照：协助方必须看到"他连上之前"主人屏幕上就有的那行 ──
    const bool sawMarker = waitFor(
        [&]() { return helperTerm->debugScreenText().contains(QStringLiteral("OWNER-SCREEN-MARKER")); }, 20000,
        "协助方屏幕上出现主人**连上之前**就有的内容（快照补屏生效）");
    if (!sawMarker) {
        printf("---- 主人的屏幕 ----\n%s---- 协助方的屏幕 ----\n%s----------------\n",
               qPrintable(ownerTerm->debugScreenText()), qPrintable(helperTerm->debugScreenText()));
    }
    check(helperTerm->gridColumns() == ownerTerm->gridColumns()
              && helperTerm->gridRows() == ownerTerm->gridRows(),
          QStringLiteral("两端网格一致（主人 %1x%2，协助方 %3x%4）")
              .arg(ownerTerm->gridColumns())
              .arg(ownerTerm->gridRows())
              .arg(helperTerm->gridColumns())
              .arg(helperTerm->gridRows()));
    // **等它一致，而不是当场比一下**：屏幕文本是异步流过来的，最后一个字节
    // （比如提示符）可能比我们等的那个子串晚到几十毫秒。瞬时比较偶尔就会失败，
    // 而真正的错位（网格不一致、快照行尾多一个换行……）是永远不会收敛的。
    waitFor([&]() { return helperTerm->debugScreenText() == ownerTerm->debugScreenText(); }, 8000,
            "两端屏幕文本逐行一致");

    // ── 主人打字 → 协助方看得到（控制权在主人手里）──
    ownerTerm->sendInput(QByteArrayLiteral("echo OWNER-TYPED-OK\r"));
    waitFor([&]() { return helperTerm->debugScreenText().contains(QStringLiteral("OWNER-TYPED-OK")); }, 15000,
            "主人打字 → 输出流到协助方");

    // ── 移交控制权 ──
    // 两端的门控/状态都是服务端广播过来才变的（单一写路径，见设计 §6.2），
    // 而且两条 WS 各自独立——**协助方先收到不意味着主人也已经收到了**，所以
    // 主人的状态要单独等，不能拿协助方的状态当代理。
    host.requestControlHolder(QStringLiteral("helper"));
    waitFor([&]() { return viewer->controlHolder() == QStringLiteral("helper"); }, 15000,
            "控制权移交给协助方（广播到达）");
    waitFor([&]() { return !ownerTerm->localInputEnabled(); }, 15000,
            "控制权在协助方时，主人的本地输入被锁");
    // 主人被锁期间敲键：连自己的 shell 都不该进（互斥控制权的核心）
    ownerTerm->sendInput(QByteArrayLiteral("echo OWNER-BLOCKED\r"));
    pumpFor(1500);
    check(!ownerTerm->debugScreenText().contains(QStringLiteral("OWNER-BLOCKED")),
          "被锁期间主人的按键没有进自己的 shell");

    // ── 协助方打字 → 进主人的 shell 执行，结果再回流 ──
    helperTerm->sendInput(QByteArrayLiteral("echo HELPER-TYPED-OK\r"));
    waitFor([&]() { return ownerTerm->debugScreenText().contains(QStringLiteral("HELPER-TYPED-OK")); }, 15000,
            "协助方打字 → 主人的 shell 真的执行了");
    waitFor([&]() { return helperTerm->debugScreenText().contains(QStringLiteral("HELPER-TYPED-OK")); }, 15000,
            "执行结果回流到协助方屏幕");
    waitFor([&]() { return helperTerm->debugScreenText() == ownerTerm->debugScreenText(); }, 8000,
            "经过一轮输入之后两端屏幕最终一致");

    // ── 收回控制权 ──
    host.requestControlHolder(QStringLiteral("owner"));
    waitFor([&]() { return viewer->controlHolder() == QStringLiteral("owner"); }, 15000, "控制权收回主人");
    waitFor([&]() { return ownerTerm->localInputEnabled(); }, 15000, "控制权收回后主人的本地输入恢复");
    helperTerm->sendInput(QByteArrayLiteral("echo HELPER-BLOCKED\r"));
    pumpFor(1500);
    check(!ownerTerm->debugScreenText().contains(QStringLiteral("HELPER-BLOCKED")),
          "没有控制权时，协助方的按键没有进主人的 shell");
    check(!viewer->extraStatus().isEmpty(), QStringLiteral("协助方状态栏给出了说明（实际：%1）").arg(viewer->extraStatus()));

    // ── 降级成只读：服务端要连带把控制权收回主人 ──
    host.requestScope(QStringLiteral("view"));
    waitFor([&]() { return viewer->scope() == QStringLiteral("view"); }, 15000, "权限降级为只读（广播到达）");
    check(viewer->controlHolder() == QStringLiteral("owner"), "降级为只读时控制权同时收回主人");
    check(viewer->extraStatus().contains(QStringLiteral("只读")),
          QStringLiteral("协助方状态栏显示只读（实际：%1）").arg(viewer->extraStatus()));

    // ── 协助方离开 → 主人收到结束，且本地输入解锁 ──
    viewer->disconnectSession();
    waitFor([&]() { return !hostFinished.isEmpty(); }, 20000, "协助方离开 → 主人收到结束");
    check(ownerTerm->localInputEnabled(), "会话结束后主人的本地输入已解锁");

    if (!hostFinished.isEmpty())
        printf("  结束原因：%s\n", qPrintable(hostFinished));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
