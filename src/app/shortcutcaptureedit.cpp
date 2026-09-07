#include "app/shortcutcaptureedit.h"

#include <QKeyEvent>

ShortcutCaptureEdit::ShortcutCaptureEdit(QWidget *parent) : QKeySequenceEdit(parent) {}

void ShortcutCaptureEdit::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Backspace && event->modifiers() == Qt::NoModifier) {
        clear();
        m_settled = true;
        emit committed(QKeySequence());
        return;
    }
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        m_settled = true;
        emit cancelled();
        return;
    }

    QKeySequenceEdit::keyPressEvent(event);

    // 基类只有在"刚完成一个完整 chord"(非纯修饰键 + 修饰键)时才会把它计入
    // keySequence()——单按一个 Ctrl/Shift 之类的修饰键不会。这个项目里的
    // 动作全部是单一组合键，收到第一个 chord 就直接算录完，不等
    // QKeySequenceEdit 理论上支持的最多 4 个 chord。
    if (!m_settled && keySequence().count() >= 1) {
        m_settled = true;
        emit committed(keySequence());
    }
}

void ShortcutCaptureEdit::focusOutEvent(QFocusEvent *event)
{
    if (!m_settled) {
        m_settled = true;
        emit cancelled();
    }
    QKeySequenceEdit::focusOutEvent(event);
}
