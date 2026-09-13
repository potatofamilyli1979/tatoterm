// 同步的另外几类（连接 / 知识库 / 团队 / 消息）落地之后，界面靠什么知道。
//
// 背景：账号资料（昵称/头像）那条链见 profile_refresh.cpp。这一份管的是**数据**
// 那几类——一轮同步把远端改动写进本地之后，界面必须跟着变，而不是等用户手动改一次
// 列表、或者重启应用。四条链的机制并不一样，这个测试把四条都钉住：
//
//   1. **连接**（ProfileStore）：它不是 QObject、**根本没有变更信号**，所以由
//      ConnectionManagerView 在 syncFinished 里显式 refreshAll()。
//   2. **知识库**（KbDocumentStore）：applyRemoteDocument() 不逐条 emit（一次 pull
//      可能上百篇），改由 SyncClient 在整批落地后调 notifyRemoteChangesApplied()
//      补发一次 documentsChanged()——文档列表、分类面板、左栏知识库角标都连的它。
//      （注意：目录的 QFileSystemWatcher 也可能因为落盘而发同一个信号，所以这一条
//      断言钉的是"界面能知道"这个结果；实测停掉那条显式通知时它仍然会响一次、只是
//      时机由 watcher 决定，不值得把"必须由哪条路径发出"写进断言。）
//   3. **团队**（TeamStore）/4. **消息**（MessageStore）：同上，一批落地后补发一次
//      teamsChanged()/messagesChanged()。不补的话，另一台设备新建的团队、别人发来
//      的消息在**已经打开的**界面上不会出现，未读角标也不变。
//
// 顺带钉住两条"别打扰用户"的性质：
//   - 只在**真的落地了至少一条**时才发信号：每 5 分钟一轮的自动同步如果每次都发，
//     团队列表/文档列表会被反复重建，把用户正在看的选中态/滚动位置顶掉；
//   - 打开中的文档在**本地没有未保存改动**时才跟着远端更新（否则远端版本会把用户
//     正在写的东西盖掉）——见 KbEditorView::refreshFromStoreIfUnmodified()。
//
// 第 6 步单独钉一个实测踩到的 500：本地记录带着"属于别的账号的 server_id"（本机
// 换过账号），服务端以前会当新记录 INSERT -> 撞主键 -> 整个 push 回 500。现在
// 服务端丢进 rejected，客户端要清掉那个坏 id、并把它当新记录重推一遍。服务端那侧
// 的对应测试见 server/sync/tests.py。
//
// 做法：起一个假的同步服务端（fakesyncserver.h），造一个**真的 ConnectionManagerView**
// （它构造时会自己 new TeamStore/MessageStore 并 attach 给 SyncClient，还会把
// KbDocumentStore 一起接上——所以这里是端到端的，不是只调 store）。
//
// 跑法（无外网、无真服务端，全程在 /tmp 沙箱里）：
//   bash tools/build_against_app.sh tools/unit-tests/sync_refresh.cpp /tmp/sync_refresh
//   QT_QPA_PLATFORM=offscreen /tmp/sync_refresh
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QPlainTextEdit>
#include <QTableWidget>
#include <QThread>
#include <cstdio>
#include <functional>

#include "connectionmanager/connectionmanagerview.h"
#include "connectionmanager/hostlistview.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "fakesyncserver.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/kbeditorview.h"
#include "messages/messagestore.h"
#include "team/teamstore.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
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

// ---- 服务端 payload 构造（字段名跟 server/ 那三个 app 的 serializer 对齐）----

static QJsonObject profileJson(const QString &id, const QString &name, const QString &host, const QString &updatedAt)
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("name")] = name;
    o[QStringLiteral("protocol")] = QStringLiteral("ssh");
    o[QStringLiteral("host")] = host;
    o[QStringLiteral("port")] = 22;
    o[QStringLiteral("username")] = QStringLiteral("root");
    o[QStringLiteral("auth_method")] = QStringLiteral("password");
    o[QStringLiteral("private_key_path")] = QString();
    o[QStringLiteral("favorite")] = false;
    o[QStringLiteral("login_command")] = QString();
    o[QStringLiteral("terminal_color_scheme")] = QString();
    o[QStringLiteral("protocol_options")] = QJsonObject();
    o[QStringLiteral("group")] = QJsonValue();
    o[QStringLiteral("tags")] = QJsonArray();
    o[QStringLiteral("jump_host")] = QJsonValue();
    // deleted_at 必须显式给 null：applyEntitiesPayload() 判的是
    // `!o.value("deleted_at").isNull()`，缺这个 key 时 value() 返回 Undefined、
    // isNull() 为 false，于是这条会被当成"远端删除"（踩过：连接一条都进不来）。
    o[QStringLiteral("deleted_at")] = QJsonValue();
    o[QStringLiteral("updated_at")] = updatedAt;
    return o;
}

static QJsonObject kbDocJson(const QString &id, const QString &title, const QString &body, const QString &updatedAt)
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("title")] = title;
    o[QStringLiteral("body")] = body;
    o[QStringLiteral("category_path")] = QString();
    o[QStringLiteral("tags")] = QJsonArray();
    o[QStringLiteral("share_scope")] = QStringLiteral("private");
    o[QStringLiteral("shared_team")] = QJsonValue();
    o[QStringLiteral("shared_editable")] = false;
    o[QStringLiteral("updated_at")] = updatedAt;
    o[QStringLiteral("deleted_at")] = QJsonValue();
    return o;
}

static QJsonObject teamJson(const QString &id, const QString &name, const QString &updatedAt)
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("name")] = name;
    o[QStringLiteral("org")] = QStringLiteral("运维部");
    o[QStringLiteral("description")] = QString();
    o[QStringLiteral("requires_approval")] = false;
    o[QStringLiteral("created_at")] = updatedAt;
    o[QStringLiteral("updated_at")] = updatedAt;
    o[QStringLiteral("deleted_at")] = QJsonValue();
    return o;
}

// userId 必须等于假 /api/me/ 返回的那个 id（7），否则 SyncClient 判不出"这条
// membership 是我自己的"（applyTeamsPayload 的 isMe），团队不会进"我的团队"。
static QJsonObject membershipJson(const QString &id, const QString &teamId, int userId, const QString &updatedAt)
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("team")] = teamId;
    o[QStringLiteral("role")] = QStringLiteral("admin");
    o[QStringLiteral("status")] = QStringLiteral("active");
    o[QStringLiteral("invite_email")] = QString();
    o[QStringLiteral("user")] = userId;
    o[QStringLiteral("user_email")] = QStringLiteral("me@example.com");
    o[QStringLiteral("user_nickname")] = QStringLiteral("我");
    o[QStringLiteral("joined_at")] = updatedAt;
    o[QStringLiteral("updated_at")] = updatedAt;
    o[QStringLiteral("deleted_at")] = QJsonValue();
    return o;
}

static QJsonObject messageJson(const QString &id, const QString &title, const QString &updatedAt)
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("category")] = QStringLiteral("system");
    o[QStringLiteral("title")] = title;
    o[QStringLiteral("body")] = QStringLiteral("正文");
    o[QStringLiteral("team")] = QJsonValue();
    o[QStringLiteral("read")] = false;
    o[QStringLiteral("resolved")] = false;
    o[QStringLiteral("resolution_text")] = QString();
    o[QStringLiteral("created_at")] = updatedAt;
    o[QStringLiteral("updated_at")] = updatedAt;
    o[QStringLiteral("deleted_at")] = QJsonValue();
    return o;
}

// 连接列表是 QTableWidget（HostListView 里唯一那个），行数 = 当前可见的连接数。
static int hostRowCount(ConnectionManagerView &view)
{
    auto *hostList = view.findChild<HostListView *>();
    auto *table = hostList == nullptr ? nullptr : hostList->findChild<QTableWidget *>();
    return table == nullptr ? -1 : table->rowCount();
}

// 编辑器里源码模式那份正文（普通模式是把同一份 markdown 渲染出来的，断言文本用
// 源码那份最直接）。
static QString editorText(KbEditorView *editor)
{
    auto *sourceEdit = editor == nullptr ? nullptr
                                         : editor->findChild<QPlainTextEdit *>(QStringLiteral("EditorSource"));
    return sourceEdit == nullptr ? QString() : sourceEdit->toPlainText();
}

int main(int argc, char **argv)
{
    // 沙箱：ProfileStore 的 SQLite、知识库文件、头像缓存都落在 /tmp 下，
    // 不碰开发机的真实数据（也不读它的 [sync] 登录态）。
    const QString sandbox = QStringLiteral("/tmp/tatoterm-sync-refresh-test");
    QDir(sandbox).removeRecursively();
    QDir().mkpath(sandbox);
    qputenv("XDG_CONFIG_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_DATA_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_CACHE_HOME", sandbox.toLocal8Bit());

    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));
    // 本机有系统代理，不禁掉的话发给 127.0.0.1 假服务端的请求会被它吞掉。
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));

    FakeSyncServer server;
    if (!server.listen()) {
        printf("[失败] 假服务端起不来\n");
        return 1;
    }
    printf("[信息] 假服务端 %s\n", qPrintable(server.baseUrl()));

    ProfileStore store;
    KbDocumentStore kbStore;
    if (!store.open(sandbox + QStringLiteral("/profiles.db")) || !kbStore.open(sandbox + QStringLiteral("/kb"))) {
        printf("[失败] 沙箱里的 store 打不开\n");
        return 1;
    }
    CredentialStore credentials;
    TrustStore trustStore;
    SyncClient client(&store, &credentials);
    client.setServerBaseUrl(server.baseUrl());

    // 真的界面。构造函数里会把 KbDocumentStore 与它自己 new 的 TeamStore/
    // MessageStore 一起 attach 给 SyncClient——同步链的几个落地阶段才会跑起来。
    ConnectionManagerView view(&store, &credentials, &client, &kbStore, &trustStore);
    view.show();
    QCoreApplication::processEvents();

    TeamStore *teamStore = view.teamStore();
    auto *messageStore = view.findChild<MessageStore *>();
    auto *editor = view.findChild<KbEditorView *>();
    if (teamStore == nullptr || messageStore == nullptr || editor == nullptr) {
        printf("[失败] 从 ConnectionManagerView 里找不到 TeamStore/MessageStore/KbEditorView\n");
        return 1;
    }

    int teamSignals = 0;
    int messageSignals = 0;
    int docSignals = 0;
    QObject::connect(teamStore, &TeamStore::teamsChanged, &view, [&teamSignals]() { ++teamSignals; });
    QObject::connect(messageStore, &MessageStore::messagesChanged, &view, [&messageSignals]() { ++messageSignals; });
    QObject::connect(&kbStore, &KbDocumentStore::documentsChanged, &view, [&docSignals]() { ++docSignals; });

    bool syncFinished = false;
    QObject::connect(&client, &SyncClient::syncFinished, &view,
                     [&syncFinished](bool ok, const QString &error) {
                         syncFinished = true;
                         if (!ok)
                             printf("[信息] 同步失败：%s\n", qPrintable(error));
                     });
    QObject::connect(&client, &SyncClient::syncFinished, &view, [&server](bool ok, const QString &) {
        if (!ok)
            printf("[信息] 假服务端收到过的请求：\n%s", qPrintable(server.dumpRequestLog()));
    });

    // 用 lambda 包一下"跑一轮同步并等它结束"，省得每处都写一遍。
    const auto roundTrip = [&]() {
        syncFinished = false;
        client.syncNow();
        return waitFor([&]() { return syncFinished; });
    };

    // ── 0) 登录 + 第一轮同步：远端什么都还没有 ──
    client.login(QStringLiteral("me@example.com"), QStringLiteral("pw"), false);
    check(waitFor([&]() { return client.isLoggedIn(); }), QStringLiteral("登录成功"));
    check(roundTrip(), QStringLiteral("登录后的第一轮同步跑完了"));
    const int hostRowsAtStart = hostRowCount(view);
    check(hostRowsAtStart == 0, QStringLiteral("一开始连接列表是空的"),
          QStringLiteral("行数 %1").arg(hostRowsAtStart));

    // ── 1) 另一台设备/网页上：加了一条连接、一篇文档、一个团队、一条消息 ──
    server.profiles = QJsonArray{profileJson(QStringLiteral("p1"), QStringLiteral("生产库"),
                                             QStringLiteral("10.0.0.1"), FakeSyncServer::isoSecondsAgo(30))};
    server.kbDocuments =
        QJsonArray{kbDocJson(QStringLiteral("d1"), QStringLiteral("远程笔记"), QStringLiteral("第一版正文"),
                             FakeSyncServer::isoSecondsAgo(30))};
    server.teams = QJsonArray{teamJson(QStringLiteral("t1"), QStringLiteral("运维一组"),
                                       FakeSyncServer::isoSecondsAgo(30))};
    server.memberships = QJsonArray{membershipJson(QStringLiteral("m1"), QStringLiteral("t1"), 7,
                                                   FakeSyncServer::isoSecondsAgo(30))};
    server.messages = QJsonArray{messageJson(QStringLiteral("msg1"), QStringLiteral("有人给你发消息"),
                                             FakeSyncServer::isoSecondsAgo(30))};
    teamSignals = messageSignals = docSignals = 0;
    check(roundTrip(), QStringLiteral("第二轮同步跑完了"));

    // 连接：ProfileStore 没有信号，靠 ConnectionManagerView 在 syncFinished 里
    // refreshAll()——这一条是人眼最直接的"另一台设备加的连接自己冒出来了"。
    const int hostRowsAfterAdd = hostRowCount(view);
    check(hostRowsAfterAdd == 1, QStringLiteral("远端新增的连接出现在主机列表里（不用手动刷新）"),
          QStringLiteral("行数 %1").arg(hostRowsAfterAdd));

    check(teamSignals > 0, QStringLiteral("团队落地后发了 teamsChanged（团队页/成员表靠它重建）"),
          QStringLiteral("发了 %1 次").arg(teamSignals));
    check(teamStore->myTeams().size() == 1, QStringLiteral("远端团队进了「我的团队」"),
          QStringLiteral("%1 个").arg(teamStore->myTeams().size()));

    check(messageSignals > 0, QStringLiteral("消息落地后发了 messagesChanged（未读角标/消息中心靠它）"),
          QStringLiteral("发了 %1 次").arg(messageSignals));
    check(messageStore->unreadCount() == 1, QStringLiteral("远端那条未读消息算进了未读数"),
          QStringLiteral("未读 %1").arg(messageStore->unreadCount()));

    check(docSignals > 0, QStringLiteral("文档落地后发了 documentsChanged（文档列表/知识库角标靠它）"),
          QStringLiteral("发了 %1 次").arg(docSignals));
    bool docOnDisk = false;
    for (const KbDocument &d : kbStore.listDocuments()) {
        if (d.id == QStringLiteral("d1") && kbStore.loadBody(d.id) == QStringLiteral("第一版正文"))
            docOnDisk = true;
    }
    check(docOnDisk, QStringLiteral("远端文档正文落到了本地磁盘"));

    // ── 2) 再来一轮、远端什么都没变：不该再发那些信号 ──
    // 不然每 5 分钟一轮的自动同步都会把列表重建一次，用户正在看的选中态/滚动
    // 位置会被顶掉（这是"只在真落地了才发"那条保护）。
    teamSignals = messageSignals = docSignals = 0;
    check(roundTrip(), QStringLiteral("第三轮同步跑完了（远端无变化）"));
    check(teamSignals == 0 && messageSignals == 0 && docSignals == 0,
          QStringLiteral("远端没变化时不发变更信号（不白重建列表）"),
          QStringLiteral("teams=%1 messages=%2 documents=%3")
              .arg(teamSignals)
              .arg(messageSignals)
              .arg(docSignals));
    check(hostRowCount(view) == 1, QStringLiteral("连接列表行数没变（重载不会把已有行弄丢）"));

    // ── 3) 打开着的文档：远端改了正文，编辑器跟着换 ──
    editor->openDocument(QStringLiteral("d1"));
    check(editorText(editor).contains(QStringLiteral("第一版正文")),
          QStringLiteral("编辑器里打开的是远端同步下来的那一版"));
    server.kbDocuments =
        QJsonArray{kbDocJson(QStringLiteral("d1"), QStringLiteral("远程笔记"), QStringLiteral("第二版正文"),
                             FakeSyncServer::isoSecondsAgo(10))};
    check(roundTrip(), QStringLiteral("第四轮同步跑完了（远端改了正文）"));
    const bool followedRemote =
        waitFor([&]() { return editorText(editor).contains(QStringLiteral("第二版正文")); });
    check(followedRemote, QStringLiteral("打开着的文档跟着远端更新了（不用重开、更不用重启）"),
          editorText(editor).left(20));

    // ── 4) 本地有未保存改动时：远端版本不许把用户写的东西盖掉 ──
    auto *sourceEdit = editor->findChild<QPlainTextEdit *>(QStringLiteral("EditorSource"));
    if (sourceEdit == nullptr) {
        printf("[失败] 找不到编辑器的源码编辑框\n");
        return 1;
    }
    sourceEdit->insertPlainText(QStringLiteral("本地未保存的改动"));
    server.kbDocuments =
        QJsonArray{kbDocJson(QStringLiteral("d1"), QStringLiteral("远程笔记"), QStringLiteral("第三版正文"),
                             FakeSyncServer::isoSecondsAgo(5))};
    check(roundTrip(), QStringLiteral("第五轮同步跑完了（远端又改了一版）"));
    check(waitFor([&]() { return kbStore.loadBody(QStringLiteral("d1")) == QStringLiteral("第三版正文"); }),
          QStringLiteral("远端那一版已经落到磁盘上"));
    check(editorText(editor).contains(QStringLiteral("本地未保存的改动")) &&
              !editorText(editor).contains(QStringLiteral("第三版正文")),
          QStringLiteral("编辑器里没保存的改动没有被远端版本覆盖"),
          editorText(editor).left(20));

    // ── 5) 远端再加一条连接：列表增量出现（重载不是"只认第一批"）──
    QJsonArray profiles = server.profiles;
    profiles.append(profileJson(QStringLiteral("p2"), QStringLiteral("测试机"), QStringLiteral("10.0.0.2"),
                                FakeSyncServer::isoSecondsAgo(5)));
    server.profiles = profiles;
    check(roundTrip(), QStringLiteral("第六轮同步跑完了"));
    const int hostRowsFinal = hostRowCount(view);
    check(hostRowsFinal == 2, QStringLiteral("再加一条远端连接也照样出现在列表里"),
          QStringLiteral("行数 %1").arg(hostRowsFinal));

    // ── 6) 服务端拒收了一条（它的 id 属于别的账号）：本地要能自愈 ──
    // 实测踩到过：本机换过账号，本地连接还带着**上一个账号分配的那个 UUID**，
    // push 上去时服务端按 owner 查不到 -> 当新记录 INSERT -> 撞主键 ->
    // psycopg2.errors.UniqueViolation -> 整个 /api/sync/push/ 回 500。表现是
    // 客户端只看到"同步失败"、账号面板的待同步计数永远清不掉，而且同一轮里排在
    // 连接后面的知识库/团队那两段全都不会执行。
    // 现在服务端把这种条目丢进 rejected（不影响同一批里其它记录），客户端收到后
    // 要把它当"新记录"再来一遍：清掉 server_id、并把 updated_at 顶到水位线之后
    // （只清 server_id 不够——它会落到水位线以下、下一轮根本不会被选中重推，
    // 这条连接就静默地再也同步不上去了）。
    const QString staleId = QStringLiteral("4dc051f9-3bb5-4fea-9ef0-24a3d92da748");
    ConnectionProfile rejectedProfile;
    rejectedProfile.name = QStringLiteral("换过账号的连接");
    rejectedProfile.host = QStringLiteral("10.0.0.8");
    rejectedProfile.port = 22;
    rejectedProfile.username = QStringLiteral("root");
    const qint64 rejectedLocalId = store.addProfile(rejectedProfile);
    store.setProfileServerId(rejectedLocalId, staleId, QDateTime::currentMSecsSinceEpoch());
    const auto rejectedRow = store.findProfile(rejectedLocalId);
    check(rejectedRow.has_value() && rejectedRow->serverId == staleId,
          QStringLiteral("本地这条先带着一个「属于别的账号的」server_id"));

    server.rejectedProfileIds = QStringList{staleId};
    check(roundTrip(), QStringLiteral("第七轮同步跑完了（服务端拒收了那个 id）"));
    const QString afterReject = store.findProfile(rejectedLocalId)->serverId;
    check(afterReject.isEmpty(),
          QStringLiteral("收到 rejected 后清掉了本地 server_id（不再拿坏 id 去撞主键）"),
          QStringLiteral("server_id=%1").arg(afterReject.isEmpty() ? QStringLiteral("<空>") : afterReject));

    // 服务端不再拒收 -> 这一轮必须真的把它重推上去，而且是**新** UUID（不是那个
    // 属于别人账号的 id）；服务端回的 id 又写回本地。这一条同时钉住"没把它弄丢"。
    server.rejectedProfileIds = QStringList();
    check(roundTrip(), QStringLiteral("第八轮同步跑完了（服务端不再拒收）"));
    const QString resentId = store.findProfile(rejectedLocalId)->serverId;
    check(!resentId.isEmpty() && resentId != staleId,
          QStringLiteral("下一轮换成了新 UUID 重新推上去（记录没丢、也没再撞主键）"),
          QStringLiteral("server_id=%1").arg(resentId.isEmpty() ? QStringLiteral("<空>") : resentId));
    check(hostRowCount(view) == 3, QStringLiteral("这条连接还在列表里"),
          QStringLiteral("行数 %1").arg(hostRowCount(view)));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
