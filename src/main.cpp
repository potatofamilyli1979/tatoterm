#include <QApplication>
#include <QDebug>
#include <QPointer>

#include "app/sessionwindow.h"
#include "app/trayicon.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/sessionview.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "style/theme.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("TatoTerm"));
    QApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    // Wayland 下任务栏/Activities 概览的图标是桌面环境按窗口的 app_id 去匹配
    // 一个已安装的 .desktop 文件(Icon= 那一行)查出来的，不是靠
    // setWindowIcon() 那个运行时像素图(那个只在 X11 的 _NET_WM_ICON 生效)。
    // 这里的 "tatoterm" 要跟 assets/tatoterm.desktop 的文件名(不含扩展名)
    // 保持一致，否则桌面环境找不到匹配、退回通用图标。
    QApplication::setDesktopFileName(QStringLiteral("tatoterm"));
    // 托盘常驻：关掉最后一个 SessionWindow 不应该退出整个程序，退出走托盘
    // 菜单的"退出 TatoTerm"——见设计稿"托盘左键：有窗口就激活置前，没有就
    // 新建窗口"这条,意味着窗口是可以被完全关闭再重新建出来的。
    QApplication::setQuitOnLastWindowClosed(false);
    // 设在 QApplication 级别：不用给每个新弹出的对话框(ConnectionDialog、
    // QuickConnectDialog……)各自 setWindowIcon()，全部继承这一份默认值。
    QApplication::setWindowIcon(theme::appIcon());

    // 顺序有讲究：watchColorScheme() 要最先调，它同步设好 darkModeFlag()
    // 的初始值，后面 applyBasePalette()/applyStyleSheet() 第一次跑的时候
    // 才能拿到正确的深浅色状态，见 theme.h 里 watchColorScheme() 的注释。
    theme::watchColorScheme(app);
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);

    ProfileStore store;
    if (!store.open())
        qWarning() << "[tatoterm] 打开连接配置数据库失败:" << store.errorString();
    CredentialStore credentials;
    // 主机指纹信任存储 + 审计日志(Phase 5"主机指纹变化"一条)——独立于
    // ProfileStore 的数据库文件，见 core/truststore.h 顶部注释。
    TrustStore trustStore;
    if (!trustStore.open())
        qWarning() << "[tatoterm] 打开主机指纹信任数据库失败:" << trustStore.errorString();

    // 账号同步(Phase 6b)——见 core/syncclient.h 顶部注释。restoreSession()
    // 只是"如果密钥链里有 refresh token 就静默续上"，读不到/换 token 失败
    // 都不会弹 UI，用户下次自己打开"账号与同步"对话框登录。
    SyncClient syncClient(&store, &credentials);
    syncClient.restoreSession();

    // "关窗口"逐条确认清单里选了"保留到后台"的会话(仅 SSH/本地，见
    // core/sessionview.h 里 supportsBackgroundKeepAlive() 的注释)——已经
    // 从原来那个 SessionWindow 的子 widget 树里摘出来了(setParent(nullptr)
    // + hide())，生命周期由这里的 QVector 接手，直到用户从托盘菜单"后台
    // 会话"里点回来，或者整个应用退出(那时候这些 QObject 会作为普通的
    // C++ 局部变量析构，不需要在这里手动 delete)。
    struct BackgroundSession
    {
        SessionView *view;
        qint64 profileId;
    };
    QVector<BackgroundSession> backgroundSessions;

    QPointer<SessionWindow> window;
    auto ensureWindow = [&]() -> SessionWindow * {
        if (window.isNull()) {
            window = new SessionWindow(&store, &credentials, &trustStore, &syncClient);
            window->setAttribute(Qt::WA_DeleteOnClose);
            QObject::connect(window, &SessionWindow::sessionMovedToBackground, &app,
                              [&backgroundSessions](SessionView *view, qint64 profileId) {
                                  backgroundSessions.append({view, profileId});
                              });
        }
        window->show();
        window->raise();
        window->activateWindow();
        return window;
    };

    TrayIcon tray;
    QObject::connect(&tray, &TrayIcon::openConnectionManagerRequested, &app,
                      [&]() { ensureWindow(); });
    QObject::connect(&tray, &TrayIcon::newLocalTerminalRequested, &app,
                      [&]() { ensureWindow()->openLocalTerminal(); });
    QObject::connect(&tray, &TrayIcon::quitRequested, &app, &QApplication::quit);
    QObject::connect(&tray, &TrayIcon::aboutToShowMenu, &app, [&]() {
        QStringList titles;
        for (const BackgroundSession &entry : backgroundSessions)
            titles << QStringLiteral("%1 · %2")
                          .arg(SessionView::protocolCode(entry.view->protocol()).toUpper(), entry.view->tabTitle());
        tray.setBackgroundSessions(titles);
    });
    QObject::connect(&tray, &TrayIcon::backgroundSessionActivateRequested, &app, [&](int index) {
        if (index < 0 || index >= backgroundSessions.size())
            return;
        const BackgroundSession entry = backgroundSessions.takeAt(index);
        ensureWindow()->addSession(entry.view, entry.profileId);
        entry.view->show();
    });
    tray.show();

    // Phase 0：启动即显示窗口，方便直接看到效果；要不要改成"仅托盘常驻、
    // 启动不弹窗"是产品层面的选择，留到后面按需调整。
    ensureWindow();

    return app.exec();
}
