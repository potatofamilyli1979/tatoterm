#include "fullscreenoverlay.h"

#include <QHBoxLayout>

FullscreenOverlay::FullscreenOverlay(QWidget *parent) : QWidget(parent)
{
    // 纯色深色背景(不用真的 alpha 混合)——这个 widget 是普通子 widget,
    // 叠在 SpiceView 上面,要做到跟底下视频画面真正的半透明混合需要
    // WA_TranslucentBackground + 顶层窗口合成器配合,兼容性/复杂度都不
    // 划算;直接用一块看起来"半透明感"的深灰色实心背景,视觉上跟大多数
    // 播放器的全屏 OSD 控制条(比如 mpv/VLC)是一个路子,足够清楚地跟底下
    // 画面区分开,不需要真正的像素混合。
    setStyleSheet(QStringLiteral(
        "FullscreenOverlay { background: #262626; border-radius: 8px; }"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);

    m_toolbar = new ActionToolbar(this);
    layout->addWidget(m_toolbar);

    // 先隐藏,只有 MainWindow 判断"进入全屏 + 鼠标靠近顶端"时才会显示。
    hide();
}

void FullscreenOverlay::repositionInParent()
{
    if (parentWidget() == nullptr) {
        return;
    }
    adjustSize();
    const int x = (parentWidget()->width() - width()) / 2;
    const int y = 6; // 离屏幕最顶端留一点点空隙,不要完全贴死
    move(x, y);
    raise();
}

void FullscreenOverlay::enterEvent(QEvent *event)
{
    emit hoverStateChanged(true);
    QWidget::enterEvent(event);
}

void FullscreenOverlay::leaveEvent(QEvent *event)
{
    emit hoverStateChanged(false);
    QWidget::leaveEvent(event);
}
