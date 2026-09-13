// 左栏"升级"图标点一下会开出**两个**升级窗口。
//
// 用户反馈的原话就是这个。取现场之后发现：点一次只开一个，**连点两下（双击、
// 或者第一下看着像没反应又点了一下）就会开出两个几何位置完全相同的窗口**——
// 第二个严丝合缝盖在第一个上面，用户看到的是"点了没反应"，窗口列表/任务栏里
// 却有两个，关掉上面那个后面还冒出一个。
//
// 根因：升级窗口有三个入口，以前三处各自 `new UpgradeDialog`：
//   1. 左栏升级图标（ConnectionManagerView::openUpgradeDialog）
//   2. 设置 · 关于页的"检查更新"（收到 updateAvailable(user=true) 之后）
//   3. 消息中心系统消息上的"查看并升级"（最终也转到 1）
// 没有一处做了"已经开着就提到前面"。现在统一走 UpgradeDialog::present()，
// 全应用最多一个。
//
// 这个测试把这几条都钉住，另外钉住两条容易在修"单实例"时踩坏的性质：
//   - 关掉之后还能再打开（别把单实例写成"开过一次就永远打不开"）；
//   - 开着的时候服务端又发了一版，要换成新的版本号（别对着过期版本点"升级"）。
//
// 跑法（无外网、无真服务端，全程在 /tmp 沙箱里）：
//   bash tools/build_against_app.sh tools/unit-tests/upgrade_window.cpp /tmp/upgrade_window
//   QT_QPA_PLATFORM=offscreen /tmp/upgrade_window
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QPushButton>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <cstdio>
#include <functional>

#include "app/badgedtoolbutton.h"
#include "app/settingsaboutpage.h"
#include "app/settingsdialog.h"
#include "app/upgradedialog.h"
#include "connectionmanager/connectionmanagerview.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "knowledgebase/kbdocumentstore.h"
#include "update/updateservice.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static bool waitFor(const std::function<bool()> &predicate, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(5);
    }
    return predicate();
}

// 极简假 releases 服务端：回一条"有新版本"。版本号可以中途改，用来测"开着窗口
// 时又发了一版"。字段名/形状照 server/releases/api.py 的 UpdateCheckView。
class FakeReleasesServer : public QObject
{
public:
    QString version = QStringLiteral("9.9.9");
    int checks = 0;

    bool listen()
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                    socket->readAll(); // 请求内容不关心（只看渠道/平台那几个 query）
                    ++checks;
                    const QJsonObject body{
                        {QStringLiteral("update_available"), true},
                        {QStringLiteral("version"), version},
                        {QStringLiteral("channel"), QStringLiteral("stable")},
                        {QStringLiteral("notes"), QStringLiteral("# 探针\n- 一些说明")},
                        {QStringLiteral("published_at"), QStringLiteral("2026-09-14T00:00:00Z")},
                        {QStringLiteral("mandatory"), false},
                        {QStringLiteral("asset"),
                         QJsonObject{{QStringLiteral("id"), QStringLiteral("1")},
                                     {QStringLiteral("platform"), QStringLiteral("linux-x86_64")},
                                     {QStringLiteral("format"), QStringLiteral("appimage")},
                                     {QStringLiteral("size"), 1024},
                                     // sha256 必须 64 位、signature 不能为空，否则
                                     // UpdateService 会当成"升级信息不完整"直接
                                     // checkFailed（见 handleReply 里那三个判断）。
                                     {QStringLiteral("sha256"), QString(64, QLatin1Char('a'))},
                                     {QStringLiteral("signature"), QStringLiteral("sig")},
                                     {QStringLiteral("url"), baseUrl() + QStringLiteral("/pkg")}}}};
                    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
                    QByteArray response;
                    response += "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n";
                    response += "Content-Length: " + QByteArray::number(payload.size()) + "\r\nConnection: close\r\n\r\n";
                    response += payload;
                    socket->write(response);
                    socket->flush();
                    socket->disconnectFromHost();
                });
            }
        });
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }

private:
    QTcpServer m_server;
};

// 当前有几个顶层升级窗口——**这就是用户说的"两个窗口"**：窗口数，不是
// findChildren 那种"对象还在但没显示"的计数。
static int upgradeWindowCount()
{
    int count = 0;
    for (QWidget *widget : QApplication::topLevelWidgets()) {
        if (qobject_cast<UpgradeDialog *>(widget) != nullptr)
            ++count;
    }
    return count;
}

static UpgradeDialog *onlyUpgradeWindow()
{
    for (QWidget *widget : QApplication::topLevelWidgets()) {
        if (auto *dialog = qobject_cast<UpgradeDialog *>(widget))
            return dialog;
    }
    return nullptr;
}

// 设置 · 关于页里那个"检查更新"按钮。
static QPushButton *aboutPageCheckButton(SettingsAboutPage *page)
{
    for (QPushButton *button : page->findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("检查更新"))
            return button;
    }
    return nullptr;
}

int main(int argc, char **argv)
{
    // 沙箱：QSettings（serverUrl / 升级开关 / 跳过版本）、ProfileStore 的 SQLite
    // 都落在 /tmp 下，不碰开发机的真实配置与真实登录态。
    const QString sandbox = QStringLiteral("/tmp/tatoterm-upgrade-window-test");
    QDir(sandbox).removeRecursively();
    QDir().mkpath(sandbox);
    qputenv("XDG_CONFIG_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_DATA_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_CACHE_HOME", sandbox.toLocal8Bit());

    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.6.5"));
    // 本机有系统代理，不禁掉的话发给 127.0.0.1 假服务端的请求会被它吞掉。
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));

    FakeReleasesServer releases;
    if (!releases.listen()) {
        printf("[失败] 假 releases 服务端起不来\n");
        return 1;
    }
    printf("[信息] 假 releases 服务端 %s\n", qPrintable(releases.baseUrl()));

    ProfileStore store;
    KbDocumentStore kbStore;
    if (!store.open(sandbox + QStringLiteral("/profiles.db")) || !kbStore.open(sandbox + QStringLiteral("/kb"))) {
        printf("[失败] 沙箱里的 store 打不开\n");
        return 1;
    }
    CredentialStore credentials;
    TrustStore trustStore;
    // 也要打开：设置页（下面那个 SettingsDialog）里的安全页会真的去查它的审计
    // 日志表，不打开会打一行 `QSqlQuery::exec: database not open`。
    trustStore.open(sandbox + QStringLiteral("/trust.db"));
    SyncClient client(&store, &credentials);

    // 真的 ConnectionManagerView（左栏图标就在这里），关掉自动检查免得定时器插进来。
    QSettings().setValue(QStringLiteral("sync/serverUrl"), releases.baseUrl());
    QSettings().setValue(QStringLiteral("upgrade/autoCheck"), false);

    ConnectionManagerView view(&store, &credentials, &client, &kbStore, &trustStore);
    view.resize(1100, 700);
    view.show();
    QCoreApplication::processEvents();

    BadgedToolButton *upgradeButton = nullptr;
    for (BadgedToolButton *button : view.findChildren<BadgedToolButton *>()) {
        if (button->toolTip() == QStringLiteral("升级"))
            upgradeButton = button;
    }
    if (upgradeButton == nullptr) {
        printf("[失败] 左栏里找不到升级按钮\n");
        return 1;
    }

    // ── 1) 还不知道有新版本时，左栏那个图标是隐身的 ──
    check(!upgradeButton->isVisible(), QStringLiteral("没查到新版本时左栏不显示升级图标"));

    // ── 2) 查到新版本：图标自己冒出来（availabilityChanged → setVisible）──
    UpdateService::instance()->checkNow(true);
    // 等待结果先存进变量再拼提示串：C++ 不保证函数实参的求值顺序，写成
    // check(waitFor(...), ..., arg(available().version)) 的话那句 arg() 可能
    // 在 waitFor 之前就跑掉、读到一个还没查到版本的空串（踩过）。
    const bool iconAppeared = waitFor([&]() { return upgradeButton->isVisible(); });
    const QString foundVersion = UpdateService::instance()->available().version;
    check(iconAppeared, QStringLiteral("查到新版本后左栏升级图标出现"),
          QStringLiteral("版本 %1").arg(foundVersion));
    check(foundVersion == QStringLiteral("9.9.9"), QStringLiteral("按钮出现是因为真查到了那个版本"),
          QStringLiteral("查到 %1").arg(foundVersion));

    // ── 3) 点一下：恰好一个升级窗口 ──
    upgradeButton->click();
    QCoreApplication::processEvents();
    UpgradeDialog *first = onlyUpgradeWindow();
    check(upgradeWindowCount() == 1 && first != nullptr, QStringLiteral("点一下左栏图标只开一个升级窗口"),
          QStringLiteral("窗口数 %1").arg(upgradeWindowCount()));
    check(first != nullptr && first->isVisible(), QStringLiteral("那个窗口是显示出来的"));

    // ── 4) 再点一下（双击/连点）：还是那一个，不新开 ──
    // 这是用户报的现象本身：以前这里会变成两个几何位置完全重合的窗口。
    const int beforeSecond = releases.checks;
    upgradeButton->click();
    QCoreApplication::processEvents();
    check(upgradeWindowCount() == 1, QStringLiteral("再点一下不会开出第二个窗口（提到前面而不是新开）"),
          QStringLiteral("窗口数 %1").arg(upgradeWindowCount()));
    check(onlyUpgradeWindow() == first, QStringLiteral("第二个窗口是同一个对象，不是新建的副本"));
    check(releases.checks == beforeSecond, QStringLiteral("点已开着的窗口不会再发一次升级检查请求"));

    // ── 5) 另一个入口（设置 · 关于页的"检查更新"）同样不会多开 ──
    SettingsDialog settings(&store, &credentials, &client, &trustStore, &kbStore, view.teamStore());
    settings.show();
    QCoreApplication::processEvents();
    auto *aboutPage = settings.findChild<SettingsAboutPage *>();
    QPushButton *checkButton = aboutPage == nullptr ? nullptr : aboutPageCheckButton(aboutPage);
    if (checkButton == nullptr) {
        printf("[失败] 设置页里找不到\"检查更新\"按钮\n");
        return 1;
    }
    checkButton->click();
    const bool aboutCheckSent = waitFor([&]() { return releases.checks > beforeSecond; });
    check(aboutCheckSent, QStringLiteral("关于页那次检查真的发出去了"));
    QCoreApplication::processEvents();
    check(upgradeWindowCount() == 1, QStringLiteral("关于页这条入口也不会多开一个（跟左栏共用一个窗口）"),
          QStringLiteral("窗口数 %1").arg(upgradeWindowCount()));

    // ── 6) 开着窗口时服务端又发了一版：换成新版本，别对着过期版本点"升级" ──
    releases.version = QStringLiteral("9.9.10");
    const int beforeRecheck = releases.checks;
    checkButton->click();
    const bool rechecked = waitFor([&]() { return releases.checks > beforeRecheck; });
    check(rechecked, QStringLiteral("第二次检查发出去了"));
    const bool switched = waitFor([&]() {
        return onlyUpgradeWindow() != nullptr &&
               onlyUpgradeWindow()->releaseVersion() == QStringLiteral("9.9.10");
    });
    UpgradeDialog *nowOpen = onlyUpgradeWindow();
    check(switched, QStringLiteral("窗口换成了新版本号（不是过期那一版）"),
          QStringLiteral("现在显示 %1")
              .arg(nowOpen == nullptr ? QStringLiteral("<没有窗口>") : nowOpen->releaseVersion()));
    check(upgradeWindowCount() == 1, QStringLiteral("换版本也没有留下两个窗口"),
          QStringLiteral("窗口数 %1").arg(upgradeWindowCount()));

    // ── 7) 关掉之后还能再打开（单实例不能写成"开过一次就永远打不开"）──
    if (nowOpen != nullptr)
        nowOpen->close();
    const bool goneAfterClose = waitFor([&]() { return upgradeWindowCount() == 0; });
    check(goneAfterClose, QStringLiteral("关掉窗口之后没有残留"),
          QStringLiteral("窗口数 %1").arg(upgradeWindowCount()));
    upgradeButton->click();
    QCoreApplication::processEvents();
    check(upgradeWindowCount() == 1, QStringLiteral("关掉之后还能重新打开"),
          QStringLiteral("窗口数 %1").arg(upgradeWindowCount()));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
