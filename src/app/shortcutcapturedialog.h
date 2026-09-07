#pragma once

#include <QKeySequence>

#include "app/framelessdialog.h"

class ShortcutCaptureEdit;
class QLabel;

// "设置 · 快捷键"页点按键单元格弹出的小弹窗——录入过程放进
// ShortcutCaptureEdit(嵌在 QTableWidget 单元格里试过，那个控件的 QSS
// min-height 不被 Qt 样式表引擎计入 sizeHint()，行高怎么调都会裁到控件
// 下边缘，见 settingsshortcutspage.cpp 的历史记录；换成独立弹窗彻底绕开
// QTableWidget 的行高/单元格几何这一整类问题，控件在自己的顶层窗口里，
// 想要多高给多高)。exec()==Accepted 时 resultSequence() 是录入的新值
// (可能为空，代表用户按 Backspace 清除绑定)；Rejected(用户按 Esc 或点了
// "取消")表示不改。
class ShortcutCaptureDialog : public FramelessDialog
{
    Q_OBJECT

public:
    ShortcutCaptureDialog(const QString &actionLabel, const QKeySequence &current, QWidget *parent = nullptr);

    QKeySequence resultSequence() const { return m_resultSequence; }

private:
    ShortcutCaptureEdit *m_captureEdit = nullptr;
    QKeySequence m_resultSequence;
};
