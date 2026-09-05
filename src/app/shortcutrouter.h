#pragma once

#include <QObject>

class QWidget;

// 窗口级快捷键——Ctrl+0/1-9/Tab 这批，注册在 SessionWindow 上
// (Qt::WindowShortcut 作用域，不管窗口内哪个子 widget 有焦点都会命中，
// 除非那个子 widget 自己声明了 ShortcutOverride 抢占这个按键组合)。
//
// 交互规格里"终端 tab 激活时单 Ctrl 组合全部透传给远端、远程桌面 tab 键鼠
// 抓取后除 Ctrl+Alt+Enter/F11 外全部透传"这套更复杂的焦点感知分发规则是
// Phase 5 的工作(见 docs/ARCHITECTURE.md)——Phase 0 用到的这几个组合
// (Ctrl+数字、Ctrl+⇧+T/W)刻意避开了终端会拦截的单 Ctrl 组合，所以普通的
// QShortcut 就够用，不需要提前实现那套更复杂的分发逻辑。
class ShortcutRouter : public QObject
{
    Q_OBJECT

public:
    explicit ShortcutRouter(QWidget *window);

signals:
    void goToConnectionTabRequested();     // Ctrl+0
    void goToSessionTabRequested(int n);   // Ctrl+1..8，n 是 1-based 位置
    void goToLastTabRequested();           // Ctrl+9
    void cycleTabRequested(bool backward); // Ctrl+Tab / Ctrl+⇧+Tab
    void newLocalTerminalRequested();      // Ctrl+⇧+T
    void closeCurrentTabRequested();       // Ctrl+⇧+W
    void quickConnectRequested();          // Ctrl+K
    void fullscreenToggleRequested();      // F11(仅远程桌面 tab 有意义，见 core/sessionview.h)
};
