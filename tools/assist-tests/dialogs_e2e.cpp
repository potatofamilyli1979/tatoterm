// 协助**界面**那套的端到端：邀请对话框 → REST → 通知口推送 → 接受对话框 → 接受。
//
// **为什么是"一个进程演一端"、跑两遍**：这个项目里"我是谁"有一处是**进程级全局**
// 的（`TeamStore::currentUserEmail()`，见 teamstore.cpp 的静态存储）——一个进程里
// 同时造主人和协助方两个身份，那个全局值会被后一个 attach 的覆盖，于是"邀请对话框
// 里成员的过滤条件"就成了错的（实测撞上：主人那边的成员列表里列出来的是主人自己，
// 因为他被当成了协助方）。真实部署里一个进程就是一个人，所以这里也按一个人一个
// 进程跑，由 run_dialogs.sh 把两个进程拉起来。
//
// 用法：dialogs_e2e <owner|helper> <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QPushButton>
#include <QTableWidget>
#include <QToolButton>
#include <cstdio>
#include <functional>

#include "app/auditlogdialog.h"
#include "assist/assistapi.h"
#include "assist/assistincomingdialog.h"
#include "assist/assistinvitecontroller.h"
#include "assist/assistinvitedialog.h"
#include "assist/assistviewersession.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "messages/messagecenterdialog.h"
#include "messages/messagemodels.h"
#include "messages/messagestore.h"
#include "team/teamstore.h"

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

// 按按钮上的文字找它——对话框里有好几个按钮，"第一个 QPushButton"不稳定。
static QPushButton *buttonWithText(QWidget *dialog, const QString &text)
{
    const QList<QPushButton *> buttons = dialog->findChildren<QPushButton *>();
    for (QPushButton *button : buttons) {
        if (button->text() == text)
            return button;
    }
    return nullptr;
}

// 按表头认表，不按 findChildren 的顺序——那是对象树里的构造顺序，猜错了就会
// 一直等一张永远不会有数据的表。
static QTableWidget *tableWithHeader(QWidget *dialog, const QString &secondColumn)
{
    for (QTableWidget *table : dialog->findChildren<QTableWidget *>()) {
        QTableWidgetItem *header = table->horizontalHeaderItem(1);
        if (header != nullptr && header->text() == secondColumn)
            return table;
    }
    return nullptr;
}

static QStringList rowAt(QTableWidget *table, int row)
{
    QStringList cells;
    for (int column = 0; column < table->columnCount(); ++column) {
        QTableWidgetItem *item = table->item(row, column);
        cells << (item != nullptr ? item->text() : QString());
    }
    return cells;
}

// ── 审计对话框的"远程协助"这一类：服务端记录真的读出来了 ──
static void checkAuditDialog(const QString &serverUrl, SyncClient *sync, const QString &expectPeer,
                             const QString &expectDirection)
{
    TrustStore trust;
    trust.open(QStringLiteral("/tmp/assist_e2e_trust.sqlite"));
    AuditLogDialog audit(&trust, sync);
    QTableWidget *assistTable = tableWithHeader(&audit, QStringLiteral("对方"));
    check(assistTable != nullptr, "审计对话框里有\"远程协助\"那张表（表头第二列是\"对方\"）");
    if (assistTable == nullptr)
        return;
    // 会话在 accept 那一刻就落库了，不必等它结束。
    if (!waitFor([&]() { return assistTable->rowCount() > 0; }, 20000, "审计对话框读到了远程协助记录")) {
        for (QLabel *label : audit.findChildren<QLabel *>())
            printf("  [状态文字] %s\n", qPrintable(label->text()));
        return;
    }
    bool foundPeer = false;
    bool foundDirection = false;
    for (int row = 0; row < assistTable->rowCount(); ++row) {
        const QStringList cells = rowAt(assistTable, row);
        if (cells.value(1) == expectPeer)
            foundPeer = true;
        if (cells.value(2) == expectDirection)
            foundDirection = true;
    }
    check(foundPeer, QStringLiteral("记录里能看到对方（%1）").arg(expectPeer));
    check(foundDirection, QStringLiteral("记录里标出了方向（%1）").arg(expectDirection));

    QLineEdit *filter = audit.findChild<QLineEdit *>();
    check(filter != nullptr, "有筛选输入框");
    if (filter != nullptr) {
        const int before = assistTable->rowCount();
        filter->setText(QStringLiteral("绝对不命中的关键字-zzz"));
        check(assistTable->rowCount() == 0, QStringLiteral("筛选不命中时表清空（原来 %1 行）").arg(before));
        filter->setText(QString());
        check(assistTable->rowCount() == before, "清掉关键字后行数恢复");
    }
    Q_UNUSED(serverUrl);
}

// ── 未登录时不能显示成一张"没有记录"的空表（两种"空"含义不同） ──
static void checkAuditDialogLoggedOut()
{
    TrustStore trust;
    trust.open(QStringLiteral("/tmp/assist_e2e_trust2.sqlite"));
    ProfileStore anonymousStore;
    anonymousStore.open(QStringLiteral("/tmp/assist_e2e_anon.sqlite"));
    CredentialStore anonymousCredentials;
    SyncClient anonymous(&anonymousStore, &anonymousCredentials);
    AuditLogDialog audit(&trust, &anonymous);
    bool explained = false;
    for (QLabel *label : audit.findChildren<QLabel *>()) {
        if (label->text().contains(QStringLiteral("登录")))
            explained = true;
    }
    check(explained, "未登录时说明了\"记录在服务端，登录后才有\"");
    const QList<QLineEdit *> filters = audit.findChildren<QLineEdit *>();
    check(filters.isEmpty() || !filters.first()->isVisible(), "未登录时不显示筛选框");
}

// ── 消息中心里那条协助消息：类别、入口、信号链 ──
static void checkMessageCenter(SyncClient &sync, MessageStore &messages, TeamStore &teams)
{
    // 那条消息是服务端在发起邀请时建的，要靠 teams pull 同步下来。
    sync.syncNow();
    if (!waitFor([&]() { return !messages.byCategory(MessageCategory::Assist).isEmpty(); }, 25000,
                 "消息中心里有这条协助消息（类别认成了\"协助\"）"))
        return;

    MessageCenterDialog center(&messages, &teams);
    int acceptRequests = 0;
    QObject::connect(&center, &MessageCenterDialog::assistAcceptRequested, &center,
                     [&]() { ++acceptRequests; });
    // 分类筛选里要有"协助"那一档（id = 枚举值 + 1，所以 Assist 必须在枚举末尾）。
    bool hasFilter = false;
    for (QToolButton *button : center.findChildren<QToolButton *>()) {
        if (button->text() == QStringLiteral("协助"))
            hasFilter = true;
    }
    check(hasFilter, "消息中心的分类筛选里有\"协助\"那一档");

    // 行里那个"接受并加入"：是个可点击的文字标签（内部的 ClickableLabel，
    // 外面认不到类型，按文字找 + 直接投鼠标事件，走的还是它的 mousePressEvent）。
    QLabel *acceptLink = nullptr;
    for (QLabel *label : center.findChildren<QLabel *>()) {
        if (label->text() == QStringLiteral("接受并加入"))
            acceptLink = label;
    }
    check(acceptLink != nullptr, "协助消息那一行上有\"接受并加入\"入口");
    if (acceptLink != nullptr) {
        const QPoint local = acceptLink->rect().center();
        QMouseEvent press(QEvent::MouseButtonPress, local, acceptLink->mapToGlobal(local), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(acceptLink, &press);
        QCoreApplication::processEvents();
        check(acceptRequests == 1, QStringLiteral("点它会把请求转出去（收到 %1 次）").arg(acceptRequests));
    }
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    // 本机系统代理会被 Qt 当成应用代理（见 tools/assist-tests/README.md）。
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    if (argc < 7) {
        printf("用法: %s <owner|helper> <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>\n",
               argv[0]);
        return 2;
    }
    const QString mode = QString::fromLocal8Bit(argv[1]);
    const QString serverUrl = QString::fromLocal8Bit(argv[2]);
    const QString teamId = QString::fromLocal8Bit(argv[3]);
    const QString ownerEmail = QString::fromLocal8Bit(argv[4]);
    const QString helperEmail = QString::fromLocal8Bit(argv[5]);
    const QString password = QString::fromLocal8Bit(argv[6]);
    const bool asOwner = mode == QStringLiteral("owner");
    if (!asOwner && mode != QStringLiteral("helper")) {
        printf("模式只能是 owner 或 helper，收到的是 %s\n", qPrintable(mode));
        return 2;
    }

    ProfileStore store;
    store.open(asOwner ? QStringLiteral("/tmp/assist_e2e_owner.sqlite")
                       : QStringLiteral("/tmp/assist_e2e_helper.sqlite"));
    CredentialStore credentials;
    SyncClient sync(&store, &credentials);
    TeamStore teams;
    sync.attachTeamStore(&teams);
    MessageStore messages(&teams);
    // MessageStore 要在登录/同步之前挂上：那条协助消息是 teams pull 落地时
    // 顺带写进 store 的（见 SyncClient::applyTeamsPayload()）。
    sync.attachMessageStore(&messages);
    // attachTeamStore() 只是把 store 挂到同步链上，**"我是谁"是 attachSyncClient()
    // 维护的**——少这一句，pull 回来的团队一条都不会出现在 myTeams() 里，现象是
    // "团队同步好了，但邀请对话框里一个团队都没有"。
    teams.attachSyncClient(&sync);
    sync.setServerBaseUrl(serverUrl);

    bool loggedIn = false;
    QString loginError;
    QObject::connect(&sync, &SyncClient::loginFinished, &app, [&](bool ok, const QString &error) {
        loggedIn = ok;
        if (!ok)
            loginError = error;
    });
    sync.login(asOwner ? ownerEmail : helperEmail, password);
    if (!waitFor([&]() { return loggedIn; }, 20000, "登录（走真实 REST）")) {
        printf("  %s\n", qPrintable(loginError));
        return 1;
    }

    AssistInviteController controller(&sync);
    controller.setEnabled(true);
    QString pushedSessionId;
    QJsonObject pushedSession;
    QObject::connect(&controller, &AssistInviteController::inviteReceived, &app,
                     [&](const QJsonObject &session) {
                         pushedSession = session;
                         pushedSessionId = AssistApi::sessionIdOf(session);
                     });
    QString acceptedSessionId;
    QObject::connect(&controller, &AssistInviteController::inviteAccepted, &app,
                     [&](const QJsonObject &session) { acceptedSessionId = AssistApi::sessionIdOf(session); });

    // TeamStore 里的团队是登录后的 teams pull 拉来的——邀请对话框能选出人来，
    // 前提就是这一步真的成功。
    if (!waitFor([&]() { return !teams.myTeams().isEmpty(); }, 25000, "团队数据同步完成（TeamStore 里有团队）"))
        return 1;

    if (asOwner) {
        // ── 主人：邀请对话框 ──
        AssistInviteDialog inviteDialog(&teams, &sync, QStringLiteral("测试终端"));
        const QList<QComboBox *> combos = inviteDialog.findChildren<QComboBox *>();
        check(combos.size() == 2,
              QStringLiteral("邀请对话框里有两个下拉框（团队/成员），实际 %1").arg(combos.size()));
        if (combos.size() != 2)
            return 1;
        check(combos.at(0)->count() >= 1, QStringLiteral("团队下拉框里有 %1 个团队").arg(combos.at(0)->count()));
        // 成员那一列显示的应当是**协助方**（不能把主人自己列进去——这个 bug 在
        // 两身份同进程的旧测试里出现过，正是拆成两进程的原因）。
        int helperIndex = -1;
        for (int i = 0; i < combos.at(1)->count(); ++i) {
            if (combos.at(1)->itemText(i).contains(helperEmail))
                helperIndex = i;
        }
        check(helperIndex >= 0, QStringLiteral("成员下拉框里是协助方（%1），显示为：%2")
                                    .arg(helperEmail, combos.at(1)->count() > 0 ? combos.at(1)->itemText(0)
                                                                                : QStringLiteral("（空）")));
        if (helperIndex < 0)
            return 1;
        for (int i = 0; i < combos.at(0)->count(); ++i) {
            if (combos.at(0)->itemData(i).toString() == teamId) {
                combos.at(0)->setCurrentIndex(i);
                break;
            }
        }
        combos.at(1)->setCurrentIndex(helperIndex);
        for (QToolButton *segment : inviteDialog.findChildren<QToolButton *>()) {
            if (segment->text().contains(QStringLiteral("操作")))
                segment->click();
        }

        QString sentSessionId;
        QString sentScope;
        QObject::connect(&inviteDialog, &AssistInviteDialog::inviteSent, &app,
                         [&](const QString &sessionId, const QString &scope) {
                             sentSessionId = sessionId;
                             sentScope = scope;
                         });
        QPushButton *sendButton = buttonWithText(&inviteDialog, QStringLiteral("发送邀请"));
        check(sendButton != nullptr && sendButton->isEnabled(), "找得到\"发送邀请\"按钮且可点");
        if (sendButton == nullptr)
            return 1;
        sendButton->click();
        if (!waitFor([&]() { return !sentSessionId.isEmpty(); }, 20000, "点下按钮之后邀请真的发出去了"))
            return 1;
        check(sentScope == QStringLiteral("control"),
              QStringLiteral("发出去的权限就是界面里选的\"可以操作\"（实际 %1）").arg(sentScope));

        // 对方接受的通知会推回主人这边（"等待对方接受"那个窗口靠它收场）。
        if (!waitFor([&]() { return acceptedSessionId == sentSessionId; }, 40000,
                     "对方接受之后，主人的通知口收到了 accepted"))
            return 1;

        checkAuditDialog(serverUrl, &sync, helperEmail, QStringLiteral("我协助他人"));
    } else {
        // ── 协助方：先看消息中心里那条，再用推送进来的邀请走接受流程 ──
        if (!waitFor([&]() { return !pushedSessionId.isEmpty(); }, 40000, "通知口收到了主人的邀请（推送）"))
            return 1;

        // 消息中心那一条（服务端在发起邀请时建的）。它靠 teams pull 同步下来，
        // 类别得被认成"协助"，并且行上要有"接受并加入"这个入口。
        checkMessageCenter(sync, messages, teams);

        AssistIncomingDialog incomingDialog(&sync, pushedSession);
        QPushButton *acceptButton = buttonWithText(&incomingDialog, QStringLiteral("接受并加入"));
        check(acceptButton != nullptr, "找得到\"接受并加入\"按钮");
        if (acceptButton == nullptr)
            return 1;
        QString acceptedId;
        QJsonObject acceptedSession;
        QObject::connect(&incomingDialog, &AssistIncomingDialog::accepted, &app,
                         [&](const QString &sessionId, const QJsonObject &session) {
                             acceptedId = sessionId;
                             acceptedSession = session;
                         });
        acceptButton->click();
        if (!waitFor([&]() { return !acceptedId.isEmpty(); }, 20000, "点下\"接受并加入\"之后真的接受了"))
            return 1;
        check(acceptedSession.value(QStringLiteral("granted_scope")).toString() == QStringLiteral("control"),
              QStringLiteral("接受后的会话带着 granted_scope=control（实际 %1）")
                  .arg(acceptedSession.value(QStringLiteral("granted_scope")).toString()));

        // 真按真实流程走下去的最后一步（建协助方的查看会话）。
        AssistViewerSession::Info info;
        info.sessionId = acceptedId;
        info.ownerName = acceptedSession.value(QStringLiteral("owner_nickname")).toString();
        info.scope = acceptedSession.value(QStringLiteral("granted_scope")).toString();
        info.holder = acceptedSession.value(QStringLiteral("control_holder")).toString();
        auto *viewer = new AssistViewerSession(&sync, info);
        waitFor([&]() { return viewer->state() == ConnectionState::Connected; }, 15000,
                "协助方的查看会话能连上数据口");
        check(viewer->scope() == QStringLiteral("control"), "查看会话拿到了正确的权限");

        checkAuditDialog(serverUrl, &sync, ownerEmail, QStringLiteral("他人协助我"));
        viewer->disconnectSession();
        delete viewer;
    }

    controller.setEnabled(false);
    checkAuditDialogLoggedOut();

    printf("\n%s（%s 端）：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", qPrintable(mode),
           g_failures);
    return g_failures == 0 ? 0 : 1;
}
