#pragma once

#include <QKeySequence>
#include <QString>

// 快捷键展示文本。macOS 用 ⌘（QKeySequence::NativeText），Linux/Windows
// 用 Ctrl；设置页和 tooltip 都走这里，避免两套文案。
QString shortcutDisplayText(const QKeySequence &sequence);

// 切换到第 N 个会话 tab 的固定展示行（不接 ShortcutRegistry）。
QString tabSwitchShortcutText();
