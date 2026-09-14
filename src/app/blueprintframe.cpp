#include "app/blueprintframe.h"

#include <QEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>

#include "style/theme.h"

BorderLayer::BorderLayer(QWidget *parent) : QWidget(parent)
{
    // 只负责画那 1px，不参与任何交互：鼠标事件穿透到下面的内容(以及
    // SessionWindow 装在 qApp 上的边缘拖拽缩放)，自己也不画背景。
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
}

void BorderLayer::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    theme::paintHairlineBorder(painter, rect());
}

void BorderLayer::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)
        update(); // 深浅色切换后发线色变了，见头文件里这条注释
    QWidget::changeEvent(event);
}

BlueprintFrame::BlueprintFrame(QWidget *parent) : QFrame(parent)
{
    // 背景色由 QSS 的 objectName 规则给（#sessionWindowCard / #DialogCard），
    // 没有 WA_StyledBackground 的话 QSS 的 background 不会画。
    setAttribute(Qt::WA_StyledBackground, true);

    // 边框层挂在**父级**(也就是挂阴影的 shell)上，不挂在自己身上：卡片里的
    // 子控件(TopBar / 状态栏 / 弹窗标题栏)会把卡片四边铺满，而它们都是 card 的
    // 子控件、永远画在 card 之后——挂在 card 里就得跟它们抢 z-order（新加一个
    // 控件就又把边框盖回去了）。挂到 shell 层则 card 里再加什么控件都盖不到它：
    // shell 的子控件只有 card 和这一层。
    QWidget *host = parentWidget() != nullptr ? parentWidget() : this;
    m_borderLayer = new BorderLayer(host);
    // objectName 只为测试/调试时找得到它(见 tools/unit-tests/window_border.cpp)，
    // 不参与 QSS 匹配。
    m_borderLayer->setObjectName(QStringLiteral("BlueprintBorderLayer"));
    syncBorderLayer();
}

void BlueprintFrame::syncBorderLayer()
{
    // 边框层盖住的矩形就是卡片自己的那份：挂在 shell 层时用 geometry()（相对
    // shell），万一没有父级、退回挂在自己身上时用 rect()。
    if (m_borderLayer->parentWidget() == this)
        m_borderLayer->setGeometry(rect());
    else
        m_borderLayer->setGeometry(geometry());
    // 挂上去之后抬到最上层：shell 里 card 先加入布局、边框层后建，本来就该在
    // 上面；这里再抬一次锁定这件事。
    m_borderLayer->raise();
}

void BlueprintFrame::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    syncBorderLayer();
}

void BlueprintFrame::moveEvent(QMoveEvent *event)
{
    QFrame::moveEvent(event);
    syncBorderLayer();
}
