#pragma once

#include <QFrame>

// 无边框窗口的"卡片"层——主窗口(SessionWindow)和所有弹窗(FramelessDialog)
// 都是同一套结构：顶层(WA_TranslucentBackground + kWindowShadowMargin 边距)
// → shell(挂 QGraphicsDropShadowEffect) → card(就是本控件)。
//
// 铺满整个卡片、只画 1px 发线边框的透明覆盖层(BlueprintFrame 的内部件)。
// 鼠标事件穿透，所以窗口边缘的拖拽缩放不受影响。
class BorderLayer : public QWidget
{
    Q_OBJECT

public:
    explicit BorderLayer(QWidget *parent);

protected:
    void paintEvent(QPaintEvent *event) override;
    // 深浅色切换时全局 QSS 重新加载(theme::applyStyleSheet())、发线色跟着变，
    // 但这种变化不会让本控件自动重绘(尺寸没变、内容也没变)，得自己接一下。
    void changeEvent(QEvent *event) override;
};

// 无边框窗口的"卡片"层——主窗口(SessionWindow)和所有弹窗(FramelessDialog)
// 都是同一套结构：顶层(WA_TranslucentBackground + kWindowShadowMargin 边距)
// → shell(挂 QGraphicsDropShadowEffect) → card(就是本控件)。
//
// 背景色仍由 QSS 提供（#sessionWindowCard / #DialogCard），**1px 发线边框由
// 里面那层 BorderLayer 画**。为什么不直接画在 card 或顶层窗口上：
//
// · 画在**顶层窗口**（透明边距那一层）上——**Qt 里父 widget 先画、子 widget
//   后画**，card 是不透明的（QSS background），边框会被 card 整个盖掉。当年
//   "右边缘和下边缘总是显示不出来"就是这么来的：右/下两条边完全落在 card
//   覆盖的像素内，被盖得一点不剩；上/左两条边恰好落在 card 之外的透明边距上，
//   看着正常——位置其实是错的。tools/unit-tests/window_border.cpp 把这条
//   复现钉住了（画在顶层的两种写法分别只活下来 48 与 1 个像素）。
//
// · 画在**card 自己的 paintEvent** 里也不行——card 里的子控件铺到卡片边缘
//   （TopBar 占掉上边整条 + 左右边上段，状态栏占掉下边一条），它们绘制在
//   card 之后，边框照样会被盖掉一部分。
//
// 所以单独一层、置顶、比所有内容后画：card 里将来再加什么子控件都不会再
// 把边框盖住——这正是这次修复要的"不会再被盖住"。
class BlueprintFrame : public QFrame
{
    Q_OBJECT

public:
    explicit BlueprintFrame(QWidget *parent = nullptr);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void moveEvent(QMoveEvent *event) override;

private:
    void syncBorderLayer();

    QWidget *m_borderLayer = nullptr;
};
