#pragma once

#include <QWidget>

class QToolButton;

// ActionToolbar:标题栏和全屏悬浮工具条共用的一排功能按钮——"发送快捷键"
// 下拉菜单、"USB 重定向"、"目录映射"、全屏/退出全屏切换。这几个按钮在两个
// 地方(停靠的标题栏 / 全屏时顶部居中悬浮条)长得、行为都完全一样,所以
// 单独做成一个可复用的 widget,而不是在两处各写一份——多屏幕切换按钮按
// 需求先不做。
//
// 这个 widget 本身不知道"怎么发送按键""怎么真正切全屏"这些逻辑,只负责
// UI 和发信号,具体动作由 MainWindow 接线到 SpiceClient / 窗口状态切换上。
class ActionToolbar : public QWidget
{
    Q_OBJECT

public:
    // 常见的、主机操作系统会直接拦截掉(到不了 QKeyEvent)的组合键,只能
    // 靠这种"菜单里选一下、直接合成一整套 scancode 序列发过去"的方式发送。
    enum class KeyCombo {
        CtrlAltDelete,   // 安全桌面/登录界面
        CtrlShiftEsc,    // 任务管理器
        AltTab,          // 切换窗口
        AltF4,           // 关闭当前窗口
        WinKey,          // 开始菜单
    };

    explicit ActionToolbar(QWidget *parent = nullptr);

    // 全屏按钮的图案/提示文字要跟当前是不是全屏状态对应,由 MainWindow 在
    // 状态变化时调用这个方法同步,不在这个 widget 内部自己猜。
    void setFullscreenState(bool isFullscreen);

signals:
    void sendKeyComboRequested(ActionToolbar::KeyCombo combo);
    void usbRedirectRequested();
    void sharedFolderRequested();
    void screenshotRequested();
    // 只用来"进入"相对鼠标模式——退出是靠 Ctrl+Alt 快捷键(相对模式下
    // 本地鼠标被 SpiceView 抓住,工具栏按钮本身够不着,做成双向切换按钮
    // 没有意义),详见 spiceview.cpp 里 keyPressEvent() 的注释。
    void relativeMouseModeRequested();
    void fullscreenToggleRequested();

private:
    QToolButton *m_fullscreenButton = nullptr;
};
