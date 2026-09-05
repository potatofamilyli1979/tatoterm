#pragma once

#include <QPixmap>
#include <QString>
#include <QWidget>

// tab 悬浮预览——鼠标停在 tab 上超过一小会儿后弹出，显示完整标题 + 该 tab
// 内容当前画面的缩略图(见 TabItem::previewRequested()/TabBar::
// tabPreviewRequested() 的注释)。跟 TabItem/HostListView 一样走自绘
// paintEvent，不拼 QLabel，跟应用其它自绘控件保持同一套写法。
//
// 用 Qt::ToolTip 窗口类型：无边框、不进任务栏、不抢焦点，行为跟原生
// tooltip 一致，不需要自己处理"点别处消失"这类逻辑——SessionWindow 直接
// 在 previewHideRequested()/tabId 变化时调 hide()。
class TabPreviewPopup : public QWidget
{
    Q_OBJECT

public:
    explicit TabPreviewPopup(QWidget *parent = nullptr);

    // anchorGlobalPos：tab 底部左下角的全局坐标，弹出位置以它为基准向右下
    // 展开，并 clamp 在锚点所在屏幕范围内不越界(右/下超出就分别贴右边缘、
    // 翻到锚点上方)。thumbnail 允许是 null pixmap——取不到画面(比如
    // grab() 失败)时只显示标题，不因为缺缩略图就整个不弹。
    void showFor(const QString &title, const QPixmap &thumbnail, const QPoint &anchorGlobalPos);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
    QPixmap m_thumbnail;
};
