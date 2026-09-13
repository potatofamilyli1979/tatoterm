// 「账号与同步」的昵称/头像必须能实时刷新。
//
// 用户反馈："账号与同步，昵称和头像功能，并不能实时更新，应用退出，再次启动
// 才会生效。" 根因是客户端**只在登录/恢复会话那一次**拉过 /api/me/，进程起来
// 之后就再也不拉了——而昵称和头像是在**网页**账号管理页改的（客户端只有"已同步
// 设备"/"管理后台"两个跳浏览器的入口，没有编辑界面），所以改完回到应用看到的
// 一直是旧值。修法两处：
//   ① 每轮同步开头刷一遍（SyncClient::beginPullChain()）——"立即同步"和 5 分钟
//      一次的自动同步都带上它；
//   ② 账号面板显示出来的时候刷一遍（AccountSyncPanel::showEvent()）。
// 顺带：/api/me/ 现在每轮同步都要走，而 access token 只有 30 分钟寿命，所以
// fetchProfile() 在 401 时会先换一个 token 再重试一次——不然进程跑过半小时之后
// 这条刷新就永远静默失败了，表现为"改了还是没用"。
//
// 这个测试拿一个**假 HTTP 服务端**（见 fakesyncserver.h）把这些串起来真跑一遍：
// 用真的 SyncClient、真的登录/同步链，只把服务端换成本地说 JSON 的桩。要钉的四条：
//   1. 登录后拿得到昵称/头像（基线，确认桩本身是通的）；
//   2. syncNow() 会重新拉一遍 /api/me/，而且头像 URL **没变**时也会重新下载
//      ——服务端换头像是覆盖同名文件、URL 不变（accounts/models.py 的
//      avatar_upload_path），"URL 相同就不下"会直接导致换不了头像；
//   3. refreshProfile()（面板显示时调的就是它）同样能刷新，而且把
//      AccountSyncPanel 真的 show() 一下也能看到它发请求；
//   4. access token 过期（服务端开始回 401）时会先换 token 再重试，而不是静默
//      失败。
//
// 同步的另外几类（连接/知识库/团队/消息）落地之后界面怎么知道，见同一个目录下的
// sync_refresh.cpp。
//
// 跑法（无外网、无真服务端，全程在 /tmp 沙箱里，不碰真实配置/密钥链）：
//   bash tools/build_against_app.sh tools/unit-tests/profile_refresh.cpp /tmp/profile_refresh
//   QT_QPA_PLATFORM=offscreen /tmp/profile_refresh
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QNetworkProxy>
#include <QThread>
#include <cstdio>
#include <functional>

#include "app/accountsyncpanel.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "fakesyncserver.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

// 转事件循环等条件成立——所有请求都在同一个线程的事件循环里跑，所以让出控制权
// 就能推进（不需要线程）。pixelColor 在空图上会刷屏警告，这里先判空。
static bool avatarIs(const QPixmap &avatar, const QColor &color)
{
    if (avatar.isNull())
        return false;
    const QImage image = avatar.toImage();
    return !image.isNull() && image.pixelColor(image.width() / 2, image.height() / 2) == color;
}

static bool waitFor(const std::function<bool()> &predicate, int timeoutMs = 8000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(5);
    }
    return predicate();
}

int main(int argc, char **argv)
{
    // 沙箱：QSettings(sync/email、sync/lastSyncedAt…)与头像缓存都写到
    // $XDG_DATA_HOME/TatoTerm/TatoTerm/ 下，不碰开发机上真实的登录态。
    const QString sandbox = QStringLiteral("/tmp/tatoterm-profile-refresh-test");
    QDir(sandbox).removeRecursively();
    QDir().mkpath(sandbox);
    qputenv("XDG_CONFIG_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_DATA_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_CACHE_HOME", sandbox.toLocal8Bit());

    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));
    // 这台机器上有应用级代理（跟 tools/unit-tests/settings_layout.cpp 里记的
    // 是同一个环境问题），不禁掉的话发给 127.0.0.1 假服务端的请求会被代理
    // 吞掉——表现为"一条请求都没到"。
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));

    FakeSyncServer server;
    if (!server.listen()) {
        printf("[失败] 假服务端起不来：%s\n", qPrintable(server.baseUrl()));
        return 1;
    }
    printf("[信息] 假服务端 %s（昵称/头像都在这上面改）\n", qPrintable(server.baseUrl()));

    ProfileStore store;
    if (!store.open(sandbox + QStringLiteral("/profiles.db"))) {
        printf("[失败] 打不开沙箱里的 ProfileStore\n");
        return 1;
    }
    CredentialStore credentials;
    SyncClient client(&store, &credentials);
    client.setServerBaseUrl(server.baseUrl());
    printf("[信息] 客户端实际用的地址：%s（假服务端：%s）\n", qPrintable(client.serverBaseUrl()),
           qPrintable(server.baseUrl()));

    int profileUpdates = 0;
    QObject::connect(&client, &SyncClient::profileUpdated, &client, [&profileUpdates]() { ++profileUpdates; });
    bool syncFinished = false;
    QObject::connect(&client, &SyncClient::syncFinished, &client,
                     [&syncFinished](bool, const QString &) { syncFinished = true; });
    // 出错时把原因打出来——"一条请求都没到"这类问题靠它定位。
    QObject::connect(&client, &SyncClient::loginFinished, &client, [](bool ok, const QString &error) {
        if (!ok)
            printf("[信息] 登录失败：%s\n", qPrintable(error));
    });
    QObject::connect(&client, &SyncClient::syncFinished, &client, [](bool ok, const QString &error) {
        if (!ok)
            printf("[信息] 同步失败：%s\n", qPrintable(error));
    });

    // ── 1) 基线：登录后昵称/头像都拿得到 ──
    // rememberMe=false：不写系统密钥链（测试不该碰用户的 keyring）。
    client.login(QStringLiteral("me@example.com"), QStringLiteral("pw"), false);
    const bool loggedIn = waitFor([&]() { return client.isLoggedIn(); });
    check(loggedIn, QStringLiteral("登录成功（假服务端发的 token 被收下了）"));
    check(waitFor([&]() { return client.currentNickname() == server.nickname; }),
          QStringLiteral("登录后昵称拿到了"), client.currentNickname());
    check(waitFor([&]() { return !client.currentAvatar().isNull(); }), QStringLiteral("登录后头像下载到了"));
    // 注意：先算出结果再拼提示——C++ 实参求值顺序未指定，写成
    // check(waitFor(...), 名称, … .arg(counter)) 时 .arg() 可能在 waitFor 之前
    // 就算好了，提示里印的是"还没开始等"时候的旧计数。
    const bool gotRedAvatar = waitFor([&]() { return avatarIs(client.currentAvatar(), Qt::red); });
    check(gotRedAvatar, QStringLiteral("下载到的是服务端当时那张（红色）头像"),
          QStringLiteral("头像请求 %1 次").arg(server.avatarRequests));
    check(server.meRequests == 1, QStringLiteral("登录链路只拉了一次 /api/me/"),
          QStringLiteral("实际 %1 次").arg(server.meRequests));
    check(waitFor([&]() { return syncFinished; }), QStringLiteral("登录后那一轮同步跑完了"));

    // ── 2) 服务端改了昵称/头像（URL 不变）→ 一轮同步就该刷新 ──
    server.nickname = QStringLiteral("新昵称");
    server.avatarPng = FakeSyncServer::makePng(Qt::blue);
    syncFinished = false;
    client.syncNow();
    check(waitFor([&]() { return syncFinished; }), QStringLiteral("syncNow() 跑完了一轮"));
    check(server.meRequests == 2,
          QStringLiteral("同步前重新拉了 /api/me/（这就是「不用重启」的修复点）"),
          QStringLiteral("实际 %1 次").arg(server.meRequests));
    check(client.currentNickname() == QStringLiteral("新昵称"), QStringLiteral("昵称跟着变了"),
          client.currentNickname());
    const bool gotBlueAvatar = waitFor([&]() { return avatarIs(client.currentAvatar(), Qt::blue); });
    check(gotBlueAvatar, QStringLiteral("头像也换了（URL 没变，仍然重新下载了）"),
          QStringLiteral("头像请求 %1 次").arg(server.avatarRequests));

    // ── 3) refreshProfile()：账号面板显示时走的就是这一条 ──
    server.nickname = QStringLiteral("第三个昵称");
    const int beforeManual = server.meRequests;
    client.refreshProfile();
    check(waitFor([&]() { return client.currentNickname() == QStringLiteral("第三个昵称"); }),
          QStringLiteral("refreshProfile() 也拉到了最新的"));
    check(server.meRequests == beforeManual + 1, QStringLiteral("refreshProfile() 真的发了一条 /api/me/"),
          QStringLiteral("%1 → %2 次").arg(beforeManual).arg(server.meRequests));

    // ── 4) 账号面板一显示就刷（AccountSyncPanel::showEvent → refreshProfile()）──
    // 这是用户真正看得见的那一半：切到"账号与同步"页 / 点开 IconRail 账号
    // 窗口时就该是最新的，既不用重启，也不用等下一轮同步。
    server.nickname = QStringLiteral("第四个昵称");
    const int beforeShow = server.meRequests;
    AccountSyncPanel panel(&client, &store);
    panel.show();
    const bool panelRefreshed =
        waitFor([&]() { return client.currentNickname() == QStringLiteral("第四个昵称"); });
    check(panelRefreshed, QStringLiteral("账号面板一显示就重新拉了资料"), client.currentNickname());
    check(server.meRequests == beforeShow + 1, QStringLiteral("面板的这次刷新真的发了一条 /api/me/"),
          QStringLiteral("%1 → %2 次").arg(beforeShow).arg(server.meRequests));
    panel.hide();

    // ── 5) access token 过期：先换 token 再重试，不许静默失败 ──
    // 不换 token 的话这里就是"每 30 分钟里有 29 分钟刷新不生效"——用户看到的
    // 还是"改了没用"。
    server.expireAccessToken();
    server.nickname = QStringLiteral("第五个昵称");
    const int refreshBefore = server.refreshRequests;
    client.refreshProfile();
    const bool refreshedAfterExpiry =
        waitFor([&]() { return client.currentNickname() == QStringLiteral("第五个昵称"); });
    check(refreshedAfterExpiry, QStringLiteral("token 过期时自动换一个再重试，昵称照样刷新"));
    check(server.refreshRequests == refreshBefore + 1,
          QStringLiteral("确实走了一次换 token（不是碰巧没到期）"),
          QStringLiteral("换 token %1 次").arg(server.refreshRequests));
    check(profileUpdates >= 5, QStringLiteral("每一步都发了 profileUpdated（界面靠它刷新）"),
          QStringLiteral("共 %1 次").arg(profileUpdates));

    // 有失败时把"假服务端到底收到了哪些请求"打出来——这类问题（请求没发、
    // 路径不对、鉴权没过）光看断言结果定位不了。
    if (g_failures > 0)
        printf("[信息] 假服务端收到过的请求：\n%s", qPrintable(server.dumpRequestLog()));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
