#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QHBoxLayout;
class QTimer;

// 远程桌面 tab 的悬浮工具条——对应设计稿 3a"03 会话窗口·SPICE/RDP tab"：
// 画面占满整个 tab，工具条悬浮在顶部居中，鼠标移到宿主 widget 顶部附近
// 才显形，其余时间隐藏，不占用画面空间。RDP/SPICE/VNC(Phase 2-4)共用
// 同一个外观和显隐逻辑，协议专属的按钮(比如 SPICE 的 USB 重定向)由各自
// 的 Session 通过 addAction() 加进来，不在这里写死。
class FloatingToolbar : public QWidget
{
    Q_OBJECT

public:
    explicit FloatingToolbar(QWidget *parent = nullptr);

    void setTitle(const QString &title);
    void setConnected(bool connected);

    // 加一个协议专属按钮，插在标题和"断开"按钮之间，返回值给调用方自己
    // 连信号。全屏/断开是每种远程桌面协议都要有的通用动作，已经内置。
    QPushButton *addAction(const QString &text);

    // 挂到 host 上：悬浮在 host 顶部居中，随 host 大小变化自动重新定位，
    // 鼠标移到 host 顶部热区内才显形，离开后延迟隐藏。
    void attachTo(QWidget *host);

signals:
    void fullscreenToggleRequested();
    void disconnectRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    void reposition();
    void scheduleHide();
    void showBar();
    void applyStatusDotStyle();

    QWidget *m_host = nullptr;
    QLabel *m_statusDot = nullptr;
    QLabel *m_titleLabel = nullptr;
    QHBoxLayout *m_actionsLayout = nullptr;
    QTimer *m_hideTimer = nullptr;
    bool m_barHovered = false;
    // setConnected() 拼的那份 setStyleSheet 用 theme:: 颜色，深浅色变化
    // 时要重新拼一遍(见 theme::styleDynamic() 的注释)，得记住"上次是什么
    // 连接状态"才知道重新拼的时候该用哪个颜色。
    bool m_connected = false;

    static constexpr int kHoverZoneHeight = 16; // host 顶部多少像素内移动鼠标算"想看工具条"
    static constexpr int kHideDelayMs = 700;
    static constexpr int kTopMargin = 16; // 工具条本身悬浮在 host 顶部往下多少像素
};
