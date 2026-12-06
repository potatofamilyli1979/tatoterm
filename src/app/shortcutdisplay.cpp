#include "app/shortcutdisplay.h"

#include <QCoreApplication>

QString shortcutDisplayText(const QKeySequence &sequence)
{
    return sequence.isEmpty() ? QCoreApplication::translate("ShortcutDisplay", "未绑定")
                              : sequence.toString(QKeySequence::NativeText);
}

QString tabSwitchShortcutText()
{
#ifdef Q_OS_MACOS
    return QStringLiteral("⌘1…8");
#else
    return QStringLiteral("Ctrl+1…8");
#endif
}
