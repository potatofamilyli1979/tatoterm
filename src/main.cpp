#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QPointer>
#include <QSettings>
#include <QTimer>

#include <cstdio>

#include <QProcess>

#include "app/sessionlayout.h"
#include "app/sessionwindow.h"
#include "app/autostart.h"
#include "core/logging.h"
#include "update/updateservice.h"
#include "app/trayicon.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/sessionview.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "app/focusringoverlay.h"
#include "core/translator.h"
#include "style/cjkfontnormalizer.h"
#include "style/theme.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // 之前这里试过强制 Fusion style 想解决下拉框箭头看不见的问题，实测
    // 引入了更大的副作用——连接管理器/知识库里好几处 1px 发线分隔线整个
    // 消失了(WA_StyledBackground + QSS border 在 Fusion 的 PE_Widget 绘制
    // 路径下、配合这台机器的 HiDPI 缩放，hairline 边框被舍入没了，这个项目
    // 已经不是第一次踩"1px 边框在某些绘制路径下消失"这类坑)。箭头看不见的
    // 真正原因后来查到是 assets/qss 里引用的 chevron-down.svg 等几个图标
    // 文件根本没有被真正加进 assets/icons.qrc(纯粹是资源缺失，跟 QStyle
    // 无关)，已经在 icons.qrc/QSS 里补上，不需要靠换 style 来"兜底"一个
    // 跟根因无关的东西——保留系统原生 style(这台机器是 qt6ct 配的 Breeze)。
    QApplication::setApplicationName(QStringLiteral("TatoTerm"));
    QApplication::setOrganizationName(QStringLiteral("TatoTerm"));
#ifdef Q_OS_WIN
    // OpenSSL 3 的 legacy provider：RDP 的 NLA/CredSSP 走 NTLM，NTLM 要 MD4，而 MD4
    // 被挪进了 legacy provider。vcpkg 的 libcrypto 把它编成独立模块(bin/legacy.dll)，
    // 不会从 exe 旁边自动加载，缺了它连只接受 NLA 的服务器会报 "no md4 support"。
    // 打包时放进 exe 旁的 ossl-modules/(见 cmake/InstallWindows.cmake)，这里指过去；
    // 用户自己设了 OPENSSL_MODULES 就不动。
    if (!qEnvironmentVariableIsSet("OPENSSL_MODULES")) {
        const QString osslModules =
            QCoreApplication::applicationDirPath() + QStringLiteral("/ossl-modules");
        if (QDir(osslModules).exists())
            qputenv("OPENSSL_MODULES", osslModules.toUtf8());
    }
#endif
    // TATOTERM_VERSION_STR 是 CMakeLists.txt 的 project(VERSION) 转过来的编译期
    // 常量(见那边 target_compile_definitions())，关于页(SettingsAboutPage)
    // 显示的版本号跟这里是同一个来源，不会对不上。
    QApplication::setApplicationVersion(QStringLiteral(TATOTERM_VERSION_STR));
    // Wayland 下任务栏/Activities 概览的图标是桌面环境按窗口的 app_id 去匹配
    // 一个已安装的 .desktop 文件(Icon= 那一行)查出来的，不是靠
    // setWindowIcon() 那个运行时像素图(那个只在 X11 的 _NET_WM_ICON 生效)。
    // 这里的 "tatoterm" 要跟 assets/tatoterm.desktop 的文件名(不含扩展名)
    // 保持一致，否则桌面环境找不到匹配、退回通用图标。
    QApplication::setDesktopFileName(QStringLiteral("tatoterm"));
    // 文件日志。必须排在 setOrganizationName/setApplicationName **之后**——
    // 日志目录是按 AppDataLocation 算的，那个值依赖这两个名字。
    logging::install();
    // 托盘常驻：关掉最后一个 SessionWindow 不应该退出整个程序，退出走托盘
    // 菜单的"退出 TatoTerm"——见设计稿"托盘左键：有窗口就激活置前，没有就
    // 新建窗口"这条,意味着窗口是可以被完全关闭再重新建出来的。
    QApplication::setQuitOnLastWindowClosed(false);
    // 设在 QApplication 级别：不用给每个新弹出的对话框(ConnectionDialog、
    // CommandPaletteDialog……)各自 setWindowIcon()，全部继承这一份默认值。
    QApplication::setWindowIcon(theme::appIcon());

    // 界面语言。**必须排在构造任何界面元素之前**：tr() 是在构造那一刻查表的，
    // 晚了的话已经建出来的那些控件不会再翻一遍。跟"缩放/界面字体"一样是"改完
    // 重启才生效"，见 core/translator.h 顶部。
    translator::install(app);

    // 顺序有讲究：watchColorScheme() 要最先调，它同步设好 darkModeFlag()
    // 的初始值，后面 applyBasePalette()/applyStyleSheet() 第一次跑的时候
    // 才能拿到正确的深浅色状态，见 theme.h 里 watchColorScheme() 的注释。
    // 自带字体必须在任何 QSS/QFont 生效之前注册，否则 "Barlow Condensed"
    // 这个族名此刻还不存在，第一次 applyStyleSheet() 就全落到候选族上。
    theme::registerBundledFonts();
    // 紧跟着注册字体后面：QSS 里那条"界面字体 + 中文字体"的族列表一挂上去，
    // Qt 就会拿中文字体当拉丁字体的回退族；压缩体(未来荧黑 Compressed 这类)
    // 会因为自报宽度 62.5% 被合成横向拉伸 1.6 倍，看起来"不是那款瘦字体"。
    // 这一步把那份副本注册进来消掉拉伸，必须赶在第一次 applyStyleSheet() 之前
    // ——见 style/cjkfontnormalizer.cpp 顶部的现象/原因/做法。
    theme::normalizeCjkFontWidth();
#ifdef Q_OS_WIN
    // Windows 上文字"像字体平滑没开"：Qt 的 DirectWrite 后端在默认 hinting 档下
    // 走全 hinting，字形被强制对齐像素网格——竖边有 ClearType 彩边，但横笔和斜笔
    // 的上下边缘完全没有抗锯齿，是一格一格的硬台阶，跟其他 Windows 程序明显不同。
    //
    // 用独立探针在 200% 缩放下逐档量过(统计笔画边缘"不带颜色的灰色过渡像素"，
    // 这类像素只来自垂直方向的抗锯齿)：
    //     PreferDefaultHinting / PreferVerticalHinting / PreferFullHinting -> 0.1%
    //     PreferNoHinting                                                -> 13.6%
    // 注意 Vertical 跟 Full 实测完全一样——Qt 文档的对照表写的是 Vertical 和
    // NoHinting 在 DirectWrite 下效果相同，跟实测不符，所以这里只能用 NoHinting。
    // 同一个探针还排除了窗口结构：普通窗口、QGraphicsDropShadowEffect 子树、
    // 无边框 + WA_TranslucentBackground(SessionWindow 的结构)三种环境逐像素一致。
    //
    // 设在应用字体上：QSS 和各处 setFont() 只指定族名/字号/字重，不碰 hinting，
    // 解析时都会从这里继承。自己拿 QFontMetrics 量字宽的地方要注意——QFontMetrics
    // 不做这种继承，量的仍是默认档，跟实际画出来的对不上；终端就是这种情况，见
    // terminal/terminalfontsettings.cpp。只在 Windows 上设：FreeType 下这个值的
    // 含义完全不同(那边默认档是跟随系统设置)。
    {
        QFont appFont = QApplication::font();
        appFont.setHintingPreference(QFont::PreferNoHinting);
        QApplication::setFont(appFont);
    }
#ifdef TATOTERM_WITH_SPICE
    // SPICE 的远程音频走 GStreamer(spice-gtk 的 spice-gstaudio)，插件是运行时按目录
    // 扫描加载的。Windows 上 GStreamer 默认去 libgstreamer DLL 所在位置的
    // ../lib/gstreamer-1.0 找——DLL 跟 exe 放在一起时那是 exe 的**上一级**目录，
    // 不在分发目录里。所以显式指到 exe 旁边的 gstreamer-1.0/，并且用 SYSTEM_PATH
    // (替换而不是追加)，免得机器上别处装的 GStreamer 插件被混着加载进来。
    // 分发里不带 gst-plugin-scanner.exe，关掉 fork 扫描、直接在进程内扫。
    // 必须在 spice-gtk 第一次初始化 GStreamer(建 playback 通道)之前设；用户自己
    // 设了环境变量的话尊重用户的。
    if (!qEnvironmentVariableIsSet("GST_PLUGIN_SYSTEM_PATH_1_0"))
        qputenv("GST_PLUGIN_SYSTEM_PATH_1_0",
                (QCoreApplication::applicationDirPath() + QStringLiteral("/gstreamer-1.0")).toUtf8());
    if (!qEnvironmentVariableIsSet("GST_REGISTRY_FORK"))
        qputenv("GST_REGISTRY_FORK", "no");
#endif
#endif
    theme::watchColorScheme(app);
    // 键盘焦点环：覆盖在焦点控件上的透明子控件，只响应键盘切换。
    new FocusRingController(&app);
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);

    // CI/打包冒烟：只初始化 QApplication + 主题/翻译，不建窗口、不连托盘、
    // 不碰数据库，打印版本和平台后退出。macOS runner 用它验证 .app 真的能
    // 启动；正常用户启动不受影响。
    if (QCoreApplication::arguments().contains(QStringLiteral("--self-test"))) {
        std::printf("TatoTerm %s\nQt %s\nplatform %s\nhigh-contrast %s\n",
                    qPrintable(QCoreApplication::applicationVersion()), qVersion(),
                    qPrintable(QSysInfo::productType()), theme::highContrast() ? "on" : "off");
        return 0;
    }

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
    // "启动时恢复上次会话"攒下来的那一份，由 ensureWindow() 在窗口**真正显示
    // 出来之后**消费掉。两份启动路径的区别只在什么时候消费它：普通启动紧接着
    // 就调 ensureWindow()，当场恢复；登录自启动(--tray)一个窗口都不建，这份快照
    // 一直等到用户第一次打开主窗口才跑起来(见本文件末尾的两条注释)。
    QVector<qint64> pendingRestoreProfileIds;
    SessionLayout pendingSessionLayout;
    bool hasPendingSessionLayout = false;
    // 只负责"把窗口建出来"，不碰显示状态——窗口的"建"与"显示"是两件事，
    // ensureWindow() 里 show() 之后还有"推迟到事件循环里再建会话"这一步。
    auto createWindow = [&]() -> SessionWindow * {
        if (window.isNull()) {
            window = new SessionWindow(&store, &credentials, &trustStore, &syncClient);
            window->setAttribute(Qt::WA_DeleteOnClose);
            QObject::connect(window, &SessionWindow::sessionMovedToBackground, &app,
                              [&backgroundSessions](SessionView *view, qint64 profileId) {
                                  backgroundSessions.append({view, profileId});
                              });
        }
        return window;
    };
    // 用户明确要窗口时(托盘左键/托盘菜单/把后台会话接回来)走这个：没有就
    // 现建一个，有就重新显示并置前——包括正处于"最小化到托盘"隐藏状态的窗口。
    //
    // 隐藏启动(--tray)攒下的"上次会话"也在这里才真正跑起来。以前那一路是
    // "把窗口建出来但不显示"，会话照跑：未显示的窗口没有真实的平台尺寸，
    // 终端控件量到的列数/行数全是错的(甚至 1×1)，PTY 就按错的尺寸开了——
    // 用户从托盘把窗口打开时看到的就是一份排版错乱的终端画面，SSH 也在后台
    // 白连了一次。现在窗口建出来了、也显示出来了，才让它恢复会话。
    auto ensureWindow = [&]() -> SessionWindow * {
        SessionWindow *w = createWindow();
        w->show();
        w->raise();
        w->activateWindow();
        if (hasPendingSessionLayout) {
            const SessionLayout layout = pendingSessionLayout;
            hasPendingSessionLayout = false;
            QTimer::singleShot(0, w, [w, layout]() { w->restoreSessionLayout(layout); });
        } else if (!pendingRestoreProfileIds.isEmpty()) {
            const QVector<qint64> ids = pendingRestoreProfileIds;
            pendingRestoreProfileIds.clear();
            // 再推迟一轮：show() 只是把窗口标记成可见，真实的窗口尺寸/布局要等
            // 事件循环跑完这一轮才定下来，此刻建的终端仍然量不到正确尺寸。
            // context 传窗口自己——窗口先被销毁时这个回调自动作废。
            QTimer::singleShot(0, w, [w, ids]() { w->restoreSessions(ids); });
        }
        return w;
    };

    TrayIcon tray;
    QObject::connect(&tray, &TrayIcon::openConnectionManagerRequested, &app,
                      [&]() { ensureWindow(); });
    // "新建本地终端"跟恢复会话同理：窗口如果是隐藏状态(最小化到托盘)被叫醒，
    // 建终端这个动作要等窗口真正显示出来、尺寸定下来之后再做。
    QObject::connect(&tray, &TrayIcon::newLocalTerminalRequested, &app, [&]() {
        SessionWindow *w = ensureWindow();
        QTimer::singleShot(0, w, [w]() { w->openLocalTerminal(); });
    });
    // 托盘左键单击：已经有本地终端就切过去，没有才新建，见
    // SessionWindow::activateOrOpenLocalTerminal()。
    QObject::connect(&tray, &TrayIcon::openLocalTerminalRequested, &app, [&]() {
        SessionWindow *w = ensureWindow();
        QTimer::singleShot(0, w, [w]() { w->activateOrOpenLocalTerminal(); });
    });
    // 直接调 QApplication::quit() 会整个跳过 SessionWindow::closeEvent()
    // (那只在真的收到 QCloseEvent 时才跑，托盘菜单"退出"这个动作根本不会
    // 关闭/触发任何窗口的 close())——"有活动会话时逐条确认/转后台保持"这
    // 一整套交互规格因此对托盘"退出"完全不生效，用户带着正连着的会话点
    // 一下"退出 TatoTerm"就直接被无声断开，没有任何提示。窗口存在时先走
    // SessionWindow::prepareToQuit()(跟 closeEvent() 共用的同一套确认/转
    // 后台逻辑，但跳过"关闭窗口=最小化到托盘"那一步判断——托盘"退出"本来
    // 就是要真退出，不该被那项设置拦下来退化成"隐藏窗口")，用户在确认
    // 弹窗里点取消就不再继续退出。窗口不存在(已经完全最小化到托盘、没有
    // 活跃 SessionWindow)时没有可确认的对象，直接退出。
    QObject::connect(&tray, &TrayIcon::quitRequested, &app, [&]() {
        if (!window.isNull() && !window->prepareToQuit())
            return;
        app.quit();
    });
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
        SessionWindow *w = ensureWindow();
        // 同上：接回来的 view 也要在窗口尺寸定下来之后再挂回去。
        QTimer::singleShot(0, w, [w, entry]() {
            w->addSession(entry.view, entry.profileId);
            entry.view->show();
        });
    });
    tray.show();
    // 检查更新：启动后等几秒再查（别跟连接、同步抢网络），之后定期查。开关在
    // 设置页"通用 · 自动检查更新"。
    UpdateService::instance()->startAutoChecks();
    // 升级装好后的"重启应用"：跟托盘"退出"走同一套——有活动会话先让用户确认，
    // 用户在确认框里取消就不重启。先把新进程拉起来再退出：拉不起来的话至少
    // 旧版还开着，不会让用户面对一个什么都没有的桌面。
    // Windows 上 program 是新版安装器(带静默安装参数)，同样是"先拉起来再退出"：安装器靠
    // /CLOSEAPPLICATIONS 等本进程退干净再换文件，装完自己把新版打开。
    QObject::connect(UpdateService::instance(), &UpdateService::restartRequested, &app,
                     [&](const QString &program, const QStringList &arguments) {
        if (!window.isNull() && !window->prepareToQuit())
            return;
        if (!QProcess::startDetached(program, arguments)) {
            qWarning() << "[update] 启动新版本失败:" << program;
            return;
        }
        app.quit();
    });

    // 设置页"通用 · 启动时恢复上次会话"——退出时(不管是托盘"退出"还是
    // 系统注销/关机发来的信号，aboutToQuit 都能收到)把当前窗口里的本地
    // 终端/SSH 会话 profile id 存一份快照；下次启动如果开关开着就读回来。
    // 存成 QStringList 而不是 QVariantList<qlonglong>——QSettings 不同后端
    // 对数值类型列表的序列化不完全一致，字符串是最保险的写法。
    // 窗口存在才写：登录自启动(--tray)下如果窗口一直没被打开过，那份快照就
    // 不该被动(此时 root 里根本没有会话，写进去只会把上一轮的快照清成空表，
    // 下次启动就没东西可恢复了)。
    QObject::connect(&app, &QApplication::aboutToQuit, &app, [&]() {
        if (window.isNull())
            return;
        window->saveSessionLayoutNow();
    });

    // 开机自启动相关——条目的路径/内容/X-GNOME 那一堆杂事全在 app/autostart.h
    // 那个模块里(设置页写/删的就是同一份)。这里两件事：
    // ① 老版本写下的条目 Exec 只有 "tatoterm"，登录后仍然会弹主窗口，跟设置页
    //    "开机自动启动 · 登录后驻留托盘，不打开窗口"的承诺不符——启动时原地
    //    升级一遍(下一次登录生效；这一次进程自己仍是被那种老条目拉起来的，
    //    照旧弹窗，不做特殊处理)；
    // ② 看这次是不是被自启动拉起来的：带 --tray 就只驻留托盘——主窗口不建、
    //    会话也不跑(这一条是本文件里最要紧的：见文件末尾)。
    //    从应用菜单/终端手动启动没有这个参数，照旧直接显示窗口。
    if (autostart::upgradeLegacyEntry())
        qInfo().noquote() << QStringLiteral("[tatoterm] 自启动条目已升级：Exec 行补上 %1(登录后只驻留托盘)")
                                  .arg(QString::fromLatin1(autostart::kTrayFlag));
    const bool startHidden =
        QCoreApplication::arguments().contains(QString::fromLatin1(autostart::kTrayFlag));

    // "启动时恢复上次会话"的快照读出来(写那一半在 aboutToQuit 里，见上面那段
    // 注释)。这里只是把它交给 pendingRestoreProfileIds，真正的恢复动作在
    // ensureWindow() 里——也就是说恢复只发生在"窗口确实被打开"之后，两条
    // 启动路径共用同一段逻辑，不再各写一份。
    if (QSettings().value(QStringLiteral("app/restoreLastSession"), false).toBool()) {
        // 优先用布局快照（tab 顺序/当前 tab/几何）；没有时退回旧的 profile id 列表。
        const QByteArray layoutJson = QSettings().value(QStringLiteral("session/lastSessionLayout")).toByteArray();
        if (!layoutJson.isEmpty()) {
            bool ok = false;
            pendingSessionLayout = SessionLayout::fromJson(layoutJson, &ok);
            hasPendingSessionLayout = ok && !pendingSessionLayout.tabs.isEmpty();
        }
        if (!hasPendingSessionLayout) {
            const QStringList ids =
                QSettings().value(QStringLiteral("session/lastSessionProfileIds")).toStringList();
            for (const QString &s : ids)
                pendingRestoreProfileIds << s.toLongLong();
        }
    }

    if (startHidden) {
        // 登录自启动：**一个窗口都不建**，只留托盘图标。以前这里是"建窗口但不
        // 显示、会话照跑"，问题是未显示的窗口没有真实尺寸——终端按错误的列数/
        // 行数开了 PTY(排版错乱)，SSH 也在用户根本没打算用的时候连上去了、
        // 白占一条连接。现在连 SessionWindow 都不构造(它一并带着连接管理器、
        // 团队/消息 store、协助通知口这些都要联网的东西)。登录后真的只剩下
        // 一个托盘图标；上面那份 pendingRestoreProfileIds 交给 ensureWindow()，
        // 用户第一次真正打开主窗口(托盘左键/托盘菜单)时才恢复。
        // 代价是"登录后不打开窗口就退出"时不会写回快照——这正好是想要的：
        // 没打开过窗口就没有任何会话状态可写，写回去只会把上次的快照清空。
        qInfo() << "[tatoterm] 以" << autostart::kTrayFlag << "启动(登录自启动)，只显示托盘图标、不建窗口";
    } else {
        ensureWindow();
    }

    return app.exec();
}
