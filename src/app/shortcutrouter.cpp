#include "app/shortcutrouter.h"

#include <QKeySequence>
#include <QShortcut>
#include <QWidget>

#include "app/shortcutregistry.h"

ShortcutRouter::ShortcutRouter(QWidget *window) : QObject(window)
{
    // 返回创建出的 QShortcut*，绑了 actionId 的调用方会存进 m_shortcuts，
    // 供后面 shortcutChanged 时找回来 setKey()；Ctrl+1..8 那个循环不需要
    // 返回值，直接丢弃。
    auto bind = [window](const QKeySequence &seq, auto &&handler) {
        auto *shortcut = new QShortcut(seq, window);
        shortcut->setContext(Qt::WindowShortcut);
        QObject::connect(shortcut, &QShortcut::activated, window, handler);
        return shortcut;
    };

    auto &registry = ShortcutRegistry::instance();
    auto bindAction = [this, &bind, &registry](const QString &actionId, auto &&handler) {
        m_shortcuts.insert(actionId, bind(registry.current(actionId), handler));
    };

    bindAction(QStringLiteral("window.goToConnectionTab"), [this]() { emit goToConnectionTabRequested(); });
    for (int n = 1; n <= 8; ++n) {
        const auto key = static_cast<Qt::Key>(Qt::Key_1 + (n - 1));
        bind(QKeySequence(Qt::CTRL | key), [this, n]() { emit goToSessionTabRequested(n); });
    }
    bindAction(QStringLiteral("window.goToLastTab"), [this]() { emit goToLastTabRequested(); });
    bindAction(QStringLiteral("window.cycleTabNext"), [this]() { emit cycleTabRequested(false); });
    bindAction(QStringLiteral("window.cycleTabPrev"), [this]() { emit cycleTabRequested(true); });
    bindAction(QStringLiteral("window.newLocalTerminal"), [this]() { emit newLocalTerminalRequested(); });
    bindAction(QStringLiteral("window.closeCurrentTab"), [this]() { emit closeCurrentTabRequested(); });
    bindAction(QStringLiteral("window.quickConnect"), [this]() { emit quickConnectRequested(); });
    bindAction(QStringLiteral("ssh.toggleFilePanel"), [this]() { emit toggleFilePanelRequested(); });
    bindAction(QStringLiteral("window.fullscreenToggle"), [this]() { emit fullscreenToggleRequested(); });

    connect(&registry, &ShortcutRegistry::shortcutChanged, this,
            [this](const QString &id, const QKeySequence &seq) {
                if (auto *shortcut = m_shortcuts.value(id))
                    shortcut->setKey(seq);
            });
}
