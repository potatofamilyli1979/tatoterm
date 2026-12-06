#pragma once

#include <QObject>
#include <QPointer>
#include <QWidget>

// 键盘焦点环：一个覆盖在焦点控件上方的透明子控件，只在键盘切换焦点时显示。
// 不依赖 QSS 的 :focus/outline（QStyleSheetStyle 对不同控件行为不一致），
// 直接用 QPainter 画 2px accent 边框；WA_TransparentForMouseEvents 保证不挡
// 鼠标事件。
class FocusRingOverlay : public QWidget
{
    Q_OBJECT

public:
    FocusRingOverlay();

    void attachTo(QWidget *target);
    void detach();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPointer<QWidget> m_target;
    QMetaObject::Connection m_targetDestroyed;
};

// 跟踪"上一次输入是键盘还是鼠标"：KeyPress 显示焦点环，MouseButtonPress
// 隐藏；焦点切换时重新定位。
class FocusRingController : public QObject
{
    Q_OBJECT

public:
    explicit FocusRingController(QObject *parent = nullptr);
    ~FocusRingController() override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refresh();

    QPointer<FocusRingOverlay> m_overlay;
    bool m_keyboard = false;
};
