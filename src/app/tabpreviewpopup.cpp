#include "app/tabpreviewpopup.h"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

#include "style/theme.h"

namespace
{
// 不能是命名空间作用域的变量(哪怕不是 constexpr)——理由见
// tabitem.cpp 同名改动的注释：命名空间作用域的初始化发生在 main() 之前，
// 那时 QApplication 还没配好组织/应用名，theme::kSpaceN() 内部读
// QSettings 会读到错的实例，把密度设置的缓存永久锁死在默认值——这是实测
// 抓到的真实 bug，不是理论风险。改成函数，调用点用到时才真正触发读取。
int kPad() { return theme::kSpace3(); }
int kGap() { return theme::kSpace2(); }
constexpr int kTitleHeight = 18;
constexpr int kMaxThumbWidth = 220;
constexpr int kMaxThumbHeight = 140;
constexpr int kMinWidth = 120;
} // namespace

TabPreviewPopup::TabPreviewPopup(QWidget *parent)
    : QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
{
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_StyledBackground, false);
}

void TabPreviewPopup::showFor(const QString &title, const QPixmap &thumbnail, const QPoint &anchorGlobalPos)
{
    m_title = title;
    m_thumbnail = thumbnail;

    const QFontMetrics titleFm(font());
    int contentWidth = qMin(titleFm.horizontalAdvance(m_title), 320);
    int contentHeight = kTitleHeight;

    QSize thumbSize;
    if (!m_thumbnail.isNull()) {
        // QPixmap::size() 是物理像素——grab() 抓下来的图在 HiDPI 屏上带着
        // >1 的 devicePixelRatio，直接拿 size() 跟 kMaxThumbWidth 这些逻辑
        // 像素常量比较，会把预览撑大成 dpr 倍(2x 屏上实测宽了整整一倍)。
        // deviceIndependentSize() 换算回逻辑像素，跟 width()/kMaxThumbWidth
        // 这些量纲对齐。
        thumbSize = m_thumbnail.deviceIndependentSize().toSize();
        thumbSize.scale(kMaxThumbWidth, kMaxThumbHeight, Qt::KeepAspectRatio);
        contentWidth = qMax(contentWidth, thumbSize.width());
        contentHeight += kGap() + thumbSize.height();
    }

    const int totalWidth = qMax(kMinWidth, contentWidth + kPad() * 2);
    const int totalHeight = contentHeight + kPad() * 2;
    resize(totalWidth, totalHeight);

    QPoint pos = anchorGlobalPos;
    if (const QScreen *screen = QGuiApplication::screenAt(anchorGlobalPos)) {
        const QRect avail = screen->availableGeometry();
        if (pos.x() + totalWidth > avail.right())
            pos.setX(avail.right() - totalWidth);
        pos.setX(qMax(pos.x(), avail.left()));
        if (pos.y() + totalHeight > avail.bottom())
            pos.setY(anchorGlobalPos.y() - totalHeight - theme::kTopBarHeight); // 翻到 tab 上方
        pos.setY(qMax(pos.y(), avail.top()));
    }
    move(pos);
    show();
    raise();
}

void TabPreviewPopup::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const QRect r = rect().adjusted(0, 0, -1, -1);
    p.fillRect(r, theme::bg());
    theme::paintBlueprintFrame(p, r);

    int y = kPad();
    QFont titleFont = font();
    titleFont.setBold(true);
    p.setFont(titleFont);
    p.setPen(theme::text());
    const QFontMetrics titleFm(titleFont);
    const QString elided = titleFm.elidedText(m_title, Qt::ElideMiddle, width() - kPad() * 2);
    p.drawText(QRect(kPad(), y, width() - kPad() * 2, kTitleHeight), Qt::AlignVCenter | Qt::AlignLeft, elided);
    y += kTitleHeight;

    if (!m_thumbnail.isNull()) {
        y += kGap();
        QSize thumbSize = m_thumbnail.deviceIndependentSize().toSize();
        thumbSize.scale(width() - kPad() * 2, kMaxThumbHeight, Qt::KeepAspectRatio);
        const int x = kPad() + (width() - kPad() * 2 - thumbSize.width()) / 2;
        const QRect targetRect(x, y, thumbSize.width(), thumbSize.height());
        // drawPixmap(target, pixmap, source) 让 QPainter 自己按 pixmap 的
        // devicePixelRatio 处理缩放，不用先手动 .scaled() 出一份物理像素
        // 尺寸算错就整个跑偏的中间产物(见上面 showFor() 的踩坑注释)。
        p.drawPixmap(targetRect, m_thumbnail, QRect(QPoint(0, 0), m_thumbnail.size()));
        p.setPen(QPen(theme::dividerColor(), 1));
        p.drawRect(targetRect.adjusted(0, 0, -1, -1));
    }
}
