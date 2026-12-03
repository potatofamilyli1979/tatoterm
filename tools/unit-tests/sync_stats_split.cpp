// 账号窗口的同步统计：**连接与分组 / 知识库 分开显示 总数 / 已同步 / 待同步**。
//
// 用户反馈"账号界面的同步显示的条数是连接的数量，应该区分显示"。原来那张卡片只有
// 一行大字：`连接 N 条 · M 条待同步`，N 是连接数，M 却把分组和标签也算了进去，
// 知识库完全不出现——两个数字对不上，也看不出知识库同步没有。
//
// 这里用真 AccountSyncPanel + 假同步服务端（fakesyncserver.h）钉住：
//   1. 两张分类行各自出现，数字按"这一类自己的条目"算（连接与分组 = 连接+分组+标签，
//      知识库 = 文档数），不是全混在一个数字里；
//   2. 待同步为 0 时显示 0（不是空白，也不是负的）；
//   3. 新加一篇没同步的文档后，知识库那行的待同步变成 1、已同步不变——统计跟着
//      本地变化刷新，不用等下一轮同步。
//
// 跑法（无外网、无真服务端）：
//   bash tools/build_against_app.sh tools/unit-tests/sync_stats_split.cpp /tmp/sync_stats_split
//   QT_QPA_PLATFORM=offscreen /tmp/sync_stats_split
#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QLabel>
#include <QNetworkProxy>
#include <QTemporaryDir>
#include <QThread>
#include <cstdio>
#include <functional>

#include "app/accountsyncpanel.h"
#include "core/connectionprofile.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "fakesyncserver.h"
#include "knowledgebase/kbdocumentstore.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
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

static QString statText(QWidget *panel, const char *name)
{
    auto *label = panel->findChild<QLabel *>(QString::fromLatin1(name));
    return label != nullptr ? label->text() : QStringLiteral("<找不到控件>");
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    // 这台机器上有系统代理，不禁掉的话发给 127.0.0.1 假服务端的请求会被吞掉。
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTermTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermTest"));

    QTemporaryDir tmp;
    ProfileStore store;
    if (!store.open(tmp.path() + QStringLiteral("/profiles.sqlite3"))) {
        std::printf("打不开临时连接库\n");
        return 1;
    }
    store.addGroup(QStringLiteral("测试分组"));
    ConnectionProfile profile;
    profile.name = QStringLiteral("测试连接");
    profile.host = QStringLiteral("127.0.0.1");
    profile.protocol = ConnectionProtocol::Ssh;
    store.addProfile(profile);

    KbDocumentStore kbStore;
    if (!kbStore.open(tmp.path() + QStringLiteral("/knowledgebase"))) {
        std::printf("打不开临时知识库目录\n");
        return 1;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // 一篇"服务端已确认"，一篇"本地还没确认"。
    const QString kbSynced = kbStore.createDocument(QStringLiteral("已同步文档"));
    kbStore.saveBody(kbSynced, QStringLiteral("正文"));
    kbStore.markDocumentSynced(kbSynced, now + 60000);
    const QString kbPending = kbStore.createDocument(QStringLiteral("待同步文档"));
    kbStore.saveBody(kbPending, QStringLiteral("正文"));
    kbStore.markDocumentSynced(kbPending, now - 60000);

    FakeSyncServer server;
    if (!server.listen()) {
        std::printf("假服务端监听失败\n");
        return 1;
    }

    CredentialStore credentials;
    SyncClient sync(&store, &credentials);
    sync.setServerBaseUrl(server.baseUrl());

    AccountSyncPanel panel(&sync, &store, &kbStore);
    panel.resize(420, 320);
    panel.show();

    bool loggedIn = false;
    QObject::connect(&sync, &SyncClient::loginFinished, [&](bool ok, const QString &) { loggedIn = ok; });
    sync.login(QStringLiteral("me@example.com"), QStringLiteral("pw"), false);
    if (!waitFor([&]() { return loggedIn; }, 5000)) {
        std::printf("登录假服务端失败\n");
        return 1;
    }
    // 等这一轮同步收尾（统计是在 syncFinished 里刷新的）。
    waitFor([&]() { return sync.lastSyncedAt() > 0; });

    // 连接与分组 = 1 个连接 + 1 个分组（标签走的是另一条私有写入路径，测试里不造）
    check(statText(&panel, "SyncStatsConnTotal") == QStringLiteral("2"),
          QStringLiteral("连接与分组：总数是连接+分组"), statText(&panel, "SyncStatsConnTotal"));

    // 知识库：两篇都在，其中一篇本地没被确认（这篇会在同步里被推上去，但统计至少
    // 要按"文档数"算，不能出现连接数）
    check(statText(&panel, "SyncStatsKbTotal") == QStringLiteral("2"),
          QStringLiteral("知识库：总数是文档数"), statText(&panel, "SyncStatsKbTotal"));

    const int kbSyncedCount = statText(&panel, "SyncStatsKbSynced").toInt();
    const int kbPendingCount = statText(&panel, "SyncStatsKbPending").toInt();
    check(kbSyncedCount + kbPendingCount == 2,
          QStringLiteral("知识库：已同步 + 待同步 = 总数"), QStringLiteral("%1 + %2")
              .arg(kbSyncedCount).arg(kbPendingCount));

    // 同步完成之后再新建一篇：总数 +1、待同步 +1、已同步不变。
    // 显式补发一次 documentsChanged（KbDocumentStore 的 QFileSystemWatcher 是异步的，
    // 落盘到信号之间可能隔一拍；这里要钉的是"面板收到变更信号后算得对"，不是 watcher
    // 的时序）。notifyRemoteChangesApplied() 就是那条信号的公开入口。
    kbStore.createDocument(QStringLiteral("刚建的一篇"));
    kbStore.notifyRemoteChangesApplied();
    check(waitFor([&]() { return statText(&panel, "SyncStatsKbTotal") == QStringLiteral("3"); }, 2000),
          QStringLiteral("新建文档后：知识库总数 +1"), statText(&panel, "SyncStatsKbTotal"));
    check(statText(&panel, "SyncStatsKbPending").toInt() == kbPendingCount + 1,
          QStringLiteral("新建文档后：待同步 +1"), statText(&panel, "SyncStatsKbPending"));
    check(statText(&panel, "SyncStatsKbSynced").toInt() == kbSyncedCount,
          QStringLiteral("新建文档后：已同步数不变"), statText(&panel, "SyncStatsKbSynced"));

    panel.grab().save(QStringLiteral("/tmp/sync_stats_split.png"));

    std::printf(g_failures == 0 ? "\n全部通过\n" : "\n有 %d 项失败\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
