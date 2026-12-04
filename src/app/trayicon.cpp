#include "app/trayicon.h"

#include <QAction>
#include <QMenu>
#include <QSettings>
#include <QSystemTrayIcon>

#include "style/theme.h"

namespace { TrayIcon *s_instance = nullptr; }

TrayIcon *TrayIcon::instance()
{
    return s_instance;
}

TrayIcon::TrayIcon(QObject *parent) : QObject(parent)
{
    m_menu = new QMenu();

    auto *newLocalTerminal = m_menu->addAction(tr("新建本地终端"));
    connect(newLocalTerminal, &QAction::triggered, this, &TrayIcon::newLocalTerminalRequested);

    auto *openManager = m_menu->addAction(tr("打开连接管理器"));
    connect(openManager, &QAction::triggered, this, &TrayIcon::openConnectionManagerRequested);

    // "后台保持"的会话——见 setBackgroundSessions() 的注释，初始是空的
    // (menuAction 隐藏)，关窗口时选了"保留到后台"才会有内容。
    m_backgroundMenu = m_menu->addMenu(tr("后台会话"));
    m_backgroundMenu->menuAction()->setVisible(false);

    m_menu->addSeparator();

    auto *quit = m_menu->addAction(tr("退出 TatoTerm"));
    connect(quit, &QAction::triggered, this, &TrayIcon::quitRequested);

    connect(m_menu, &QMenu::aboutToShow, this, &TrayIcon::aboutToShowMenu);

    s_instance = this;
    m_icon = new QSystemTrayIcon(theme::appIcon(), this);
    m_icon->setToolTip(QStringLiteral("TatoTerm"));
    m_icon->setContextMenu(m_menu);

    connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        // Trigger = 左键单击(部分平台上双击也会先收到一次 Trigger)。右键
        // 由 setContextMenu() 自动处理，不需要在这里判断 Context 这个原因。
        // 设置页"通用 · 托盘左键单击"——只影响"没有窗口"这种情形，见
        // settingsgeneralpage.cpp 那一行的提示文案。"打开连接管理器"跟菜单里
        // 那一项共用信号；"打开本地终端"则单发 openLocalTerminalRequested()，
        // 已有终端时切过去而不是再开一个(见那个信号的注释)。
        if (reason == QSystemTrayIcon::Trigger) {
            const QString mode = QSettings()
                                      .value(QStringLiteral("app/trayLeftClick"), QStringLiteral("openManager"))
                                      .toString();
            if (mode == QStringLiteral("newTerminal"))
                emit openLocalTerminalRequested();
            else
                emit openConnectionManagerRequested();
        }
    });
}

void TrayIcon::notify(const QString &title, const QString &body)
{
    if (m_icon != nullptr && QSystemTrayIcon::supportsMessages())
        m_icon->showMessage(title, body, QSystemTrayIcon::Information, 6000);
}

void TrayIcon::show()
{
    m_icon->show();
}

void TrayIcon::setBackgroundSessions(const QStringList &titles)
{
    m_backgroundMenu->clear();
    for (int i = 0; i < titles.size(); ++i) {
        auto *action = m_backgroundMenu->addAction(titles.at(i));
        connect(action, &QAction::triggered, this, [this, i]() { emit backgroundSessionActivateRequested(i); });
    }
    m_backgroundMenu->menuAction()->setVisible(!titles.isEmpty());
}
