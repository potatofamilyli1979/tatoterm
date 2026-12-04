#pragma once

#include <QToolButton>

// 标题栏/弹窗右上角的窗口控制按钮（最小化 / 最大化 / 还原 / 关闭）。
//
// 不用 QToolButton 的文字画 — □ ✕：这个 app 的界面字体是 Barlow Condensed，
// 这些符号在 13–15px 下栅格化得很淡，而且窗口非激活时文字会按 Inactive
// 调色板组绘制，几乎看不见（用户反馈过：弹窗刚打开时 ✕ 要点了里面的控件才
// 变深）。这里统一用 QPainter 画线，颜色实时取 theme::text()——浅色主题深、
// 深色主题浅，跟窗口激活态无关；悬停照旧 accent 底 + 白色线条。
class WindowControlButton : public QToolButton
{
    Q_OBJECT

public:
    enum class Glyph
    {
        Close,
        Minimize,
        Maximize,
        Restore,
        Plus,
    };

    explicit WindowControlButton(Glyph glyph, QWidget *parent = nullptr);

    void setGlyph(Glyph glyph);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    Glyph m_glyph;
};
