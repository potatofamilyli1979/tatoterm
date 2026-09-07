#pragma once

#include <QAbstractButton>

// 设置面板用的手绘布尔开关——设计稿明确要求"不要用 QCheckBox 硬撑"
// (design/TatoTerm_8a/design/qt/readme.md 的"QSS 做不到、需要代码画的部分"
// 第 8 条)：32×18 轨道，开态 theme::accent() 底、关态 theme::neutral300() 底，
// 14×14 方形旋钮(方角，这个 app 全局圆角为 0)填 theme::bg()(制造"镂空"观感)，
// 2px 内边距。即时切换，不做位移动画(readme 里动画是可选项，这一轮从简)。
class SettingsSwitch : public QAbstractButton
{
    Q_OBJECT

public:
    explicit SettingsSwitch(QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
};
