// 焦点环 × 模态弹窗（回归：关闭命令面板会让整个 app 退出）。
//
// 根因：FocusRingOverlay 会把自己挂到"焦点控件所在的窗口"下。焦点进弹窗时，
// 它成了弹窗的子控件；弹窗关闭析构时焦点切回主窗口的 focusChanged 正好在
// 析构过程中触发 attachTo()，踩到正在销毁的窗口 -> SIGSEGV。修法是焦点环
// 不再往 QDialog 里挂，并对 QPointer 为空/目标被销毁做保护。
//
// 这个测试用最小窗口复现同一时序：键盘焦点 -> 打开模态 QDialog（里面有输入
// 框）-> 关闭 -> 再转一圈事件循环。修之前这里会段错误。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/focus_ring_dialog.cpp /tmp/focus_ring_dialog
//   QT_QPA_PLATFORM=offscreen /tmp/focus_ring_dialog
#include <QApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <cstdio>

#include "app/focusringoverlay.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    FocusRingController controller(&app);

    QWidget main;
    auto *layout = new QVBoxLayout(&main);
    auto *button = new QPushButton(QStringLiteral("focus me"), &main);
    layout->addWidget(button);
    main.resize(320, 200);
    main.show();
    button->setFocus();
    QApplication::processEvents();

    // 让 controller 认为"上一次输入是键盘"，这样它才会显示焦点环。
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QApplication::sendEvent(button, &key);
    QApplication::processEvents();

    // 模态弹窗里放一个输入框：打开时焦点会进弹窗，关闭时焦点回主窗口。
    QDialog dialog(&main);
    auto *dialogLayout = new QVBoxLayout(&dialog);
    dialogLayout->addWidget(new QLineEdit(&dialog));
    QTimer::singleShot(100, &dialog, &QDialog::reject);
    dialog.exec();

    QApplication::processEvents();
    main.activateWindow();
    button->setFocus();
    QApplication::processEvents();

    std::printf("[通过] 弹窗关闭后主窗口还活着、焦点环没有踩到已销毁的窗口\n");
    std::printf("\n全部通过（失败 0 项）\n");
    return 0;
}
