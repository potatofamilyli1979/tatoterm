#pragma once

#include <QToolButton>

// 标题栏/弹窗右上角的关闭按钮。
//
// 不用 QToolButton 自带的文字画 ✕：这个 app 的界面字体是 Barlow Condensed，
// 它在 13–15px 下的 ✕（U+2715）栅格化后几乎看不见（浅色主题上是一道极淡的
// 灰线，悬停换成白字蓝底才清楚）。这里直接用 QPainter 画两条线，颜色取
// theme::text()（浅色主题深、深色主题浅），悬停时 accent 底 + 白线。
class WindowCloseButton : public QToolButton
{
    Q_OBJECT

public:
    explicit WindowCloseButton(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
};
