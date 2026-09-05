#include "actiontoolbar.h"

#include <QAction>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>

namespace {
// 统一一下按钮的观感:扁平、无边框,跟悬浮工具条/标题栏的深色背景融合在
// 一起,不用额外画边框/阴影。字号/内边距用样式表统一调,不用每个按钮单独
// 设置一遍。
const char *kButtonStyle =
    "QToolButton {"
    "  color: #e8e8e8;"
    "  background: transparent;"
    "  border: none;"
    "  padding: 4px 10px;"
    "  border-radius: 4px;"
    "}"
    "QToolButton:hover { background: rgba(255,255,255,40); }"
    "QToolButton:pressed { background: rgba(255,255,255,70); }"
    "QToolButton::menu-indicator { image: none; }"; // 自己在文字里带了下拉箭头,不用系统再画一个
} // namespace

ActionToolbar::ActionToolbar(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(2);

    // ---- 发送快捷键 ----
    auto *keyButton = new QToolButton(this);
    keyButton->setText(QStringLiteral("发送按键 ▾"));
    keyButton->setToolTip(QStringLiteral("发送主机操作系统会拦截、发不到虚拟机里的组合键"));
    keyButton->setStyleSheet(kButtonStyle);
    keyButton->setPopupMode(QToolButton::InstantPopup);

    auto *keyMenu = new QMenu(keyButton);
    auto addComboAction = [this, keyMenu](const QString &text, KeyCombo combo) {
        QAction *action = keyMenu->addAction(text);
        connect(action, &QAction::triggered, this,
                [this, combo]() { emit sendKeyComboRequested(combo); });
    };
    addComboAction(QStringLiteral("Ctrl + Alt + Delete"), KeyCombo::CtrlAltDelete);
    addComboAction(QStringLiteral("Ctrl + Shift + Esc(任务管理器)"), KeyCombo::CtrlShiftEsc);
    addComboAction(QStringLiteral("Alt + Tab(切换窗口)"), KeyCombo::AltTab);
    addComboAction(QStringLiteral("Alt + F4(关闭窗口)"), KeyCombo::AltF4);
    addComboAction(QStringLiteral("Win 键(开始菜单)"), KeyCombo::WinKey);
    keyButton->setMenu(keyMenu);
    layout->addWidget(keyButton);

    // ---- USB 重定向 ----
    auto *usbButton = new QToolButton(this);
    usbButton->setText(QStringLiteral("USB 重定向"));
    usbButton->setToolTip(QStringLiteral("USB 设备重定向"));
    usbButton->setStyleSheet(kButtonStyle);
    connect(usbButton, &QToolButton::clicked, this, &ActionToolbar::usbRedirectRequested);
    layout->addWidget(usbButton);

    // ---- 目录映射 ----
    auto *sharedFolderButton = new QToolButton(this);
    sharedFolderButton->setText(QStringLiteral("目录映射"));
    sharedFolderButton->setToolTip(QStringLiteral("把本地目录映射给云电脑"));
    sharedFolderButton->setStyleSheet(kButtonStyle);
    connect(sharedFolderButton, &QToolButton::clicked, this, &ActionToolbar::sharedFolderRequested);
    layout->addWidget(sharedFolderButton);

    // ---- 截屏 ----
    auto *screenshotButton = new QToolButton(this);
    screenshotButton->setText(QStringLiteral("截屏"));
    screenshotButton->setToolTip(QStringLiteral("把当前画面另存为图片"));
    screenshotButton->setStyleSheet(kButtonStyle);
    connect(screenshotButton, &QToolButton::clicked, this, &ActionToolbar::screenshotRequested);
    layout->addWidget(screenshotButton);

    // ---- 相对鼠标模式 ----
    // 暂时隐藏这个入口:相对鼠标模式依赖 host-recorder 不再作为第二个
    // SPICE 客户端连接虚拟机(否则 spice-server 的 mouse-mode 仲裁会跟这个
    // 模式打架,表现为指针抖动/提示闪烁,见 spiceview.h 里
    // setRelativeMouseMode() 的详细注释)。host-recorder 那边为了保住画面
    // 流畅度(VNC 抓屏方案在 QXL 虚拟显卡上效率明显更差)又换回了 SPICE
    // 直连、双客户端的方案,相对鼠标模式因此暂时没法稳定使用。按钮和它
    // 背后的功能代码都还在(没有删除,`connect` 保留),只是不再展示给
    // 用户点——host-recorder 那边如果以后找到不影响画面质量的办法解决
    // mouse-mode 仲裁问题,把下面这行 setVisible(false) 删掉就能恢复。
    auto *relativeMouseButton = new QToolButton(this);
    relativeMouseButton->setText(QStringLiteral("相对鼠标"));
    relativeMouseButton->setToolTip(
        QStringLiteral("切到相对鼠标模式(适合游戏等需要相对位移的场景),"
                        "进入后按 Ctrl+Alt 退出"));
    relativeMouseButton->setStyleSheet(kButtonStyle);
    connect(relativeMouseButton, &QToolButton::clicked, this,
            &ActionToolbar::relativeMouseModeRequested);
    layout->addWidget(relativeMouseButton);
    relativeMouseButton->setVisible(false);

    // ---- 全屏/退出全屏 ----
    m_fullscreenButton = new QToolButton(this);
    m_fullscreenButton->setStyleSheet(kButtonStyle);
    setFullscreenState(false);
    connect(m_fullscreenButton, &QToolButton::clicked, this,
            &ActionToolbar::fullscreenToggleRequested);
    layout->addWidget(m_fullscreenButton);
}

void ActionToolbar::setFullscreenState(bool isFullscreen)
{
    if (!m_fullscreenButton) {
        return;
    }
    if (isFullscreen) {
        m_fullscreenButton->setText(QStringLiteral("⤢ 退出全屏"));
        m_fullscreenButton->setToolTip(QStringLiteral("退出全屏,恢复成窗口"));
    } else {
        m_fullscreenButton->setText(QStringLiteral("⛶ 全屏"));
        m_fullscreenButton->setToolTip(QStringLiteral("全屏显示"));
    }
}
