#include "app/shortcutrouter.h"

#include <QKeySequence>
#include <QShortcut>
#include <QWidget>

ShortcutRouter::ShortcutRouter(QWidget *window) : QObject(window)
{
    auto bind = [window](const QKeySequence &seq, auto &&handler) {
        auto *shortcut = new QShortcut(seq, window);
        shortcut->setContext(Qt::WindowShortcut);
        QObject::connect(shortcut, &QShortcut::activated, window, handler);
    };

    bind(QKeySequence(Qt::CTRL | Qt::Key_0), [this]() { emit goToConnectionTabRequested(); });
    for (int n = 1; n <= 8; ++n) {
        const auto key = static_cast<Qt::Key>(Qt::Key_1 + (n - 1));
        bind(QKeySequence(Qt::CTRL | key), [this, n]() { emit goToSessionTabRequested(n); });
    }
    bind(QKeySequence(Qt::CTRL | Qt::Key_9), [this]() { emit goToLastTabRequested(); });
    bind(QKeySequence(Qt::CTRL | Qt::Key_Tab), [this]() { emit cycleTabRequested(false); });
    bind(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), [this]() { emit cycleTabRequested(true); });
    bind(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), [this]() { emit newLocalTerminalRequested(); });
    bind(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W), [this]() { emit closeCurrentTabRequested(); });
    bind(QKeySequence(Qt::CTRL | Qt::Key_K), [this]() { emit quickConnectRequested(); });
    bind(QKeySequence(Qt::Key_F11), [this]() { emit fullscreenToggleRequested(); });
}
