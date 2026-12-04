#include "app/tabitem.h"

#include <QEnterEvent>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

#include "style/osicons.h"
#include "style/theme.h"

namespace
{
// 不再是 constexpr 常量、也不能是命名空间作用域的 const 变量——
// theme::kSpaceN() 现在是运行时函数(信息密度设置接进去之后，见
// style/theme.h)。命名空间作用域的变量会在 main() 开始之前的"静态初始化"
// 阶段就完成初始化，那时候 QApplication 还没构造、
// setOrganizationName()/setApplicationName() 还没调用，theme::kSpace3()
// 内部读 QSettings 会读到一个组织/应用名都没配置好的实例，把
// densityModeFlag() 的缓存永久"毒死"成默认值(这是实测抓到的真实 bug：
// 不管 QSettings 文件里存的是什么，进程全程都读到 "medium")。改成函数，
// 调用点(paintEvent 等)每次用到时才真正调 theme::kSpace3()，那时候早就
// 过了 main() 里配置 QApplication 名字的阶段，不会有这个问题。
int kHPad() { return theme::kSpace3(); }
int kGap() { return theme::kSpace2(); }
constexpr int kCloseSize = 16;
// 悬停多久才弹预览——太短的话鼠标划过时会疯狂闪现，跟原生 tooltip 的
// 延迟感保持接近即可。
constexpr int kPreviewDelayMs = 400;
// 发行版图标的逻辑尺寸。tab 高 40、文字 15px 左右，14px 的图标跟它齐平；
// 再大就会把标题挤到省略号。
constexpr int kOsIconSize = 14;
// 连接 tab 上的品牌 logo 尺寸，以及它和字标之间的间距。
constexpr int kBrandIconSize = 14;
constexpr int kBrandGap = 6;
} // namespace

TabItem::TabItem(Kind kind, QWidget *parent) : QWidget(parent), m_kind(kind)
{
    setFixedHeight(theme::kTopBarHeight);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);

    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(kPreviewDelayMs);
    connect(m_previewTimer, &QTimer::timeout, this, &TabItem::previewRequested);
}

void TabItem::setProtocolCode(const QString &code)
{
    m_protocolCode = code;
    update();
}

void TabItem::setTitleText(const QString &text)
{
    m_title = text;
    updateGeometry();
    update();
}

void TabItem::setOsIcon(const QString &osId)
{
    if (m_osId == osId)
        return;
    m_osId = osId;
    // 图标会改变 tab 的宽度（sizeHint 里算了它），所以两个都要调。
    updateGeometry();
    update();
}

void TabItem::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    update();
}

void TabItem::setConnected(bool connected)
{
    m_connected = connected;
    update();
}

void TabItem::setStatusText(const QString &text)
{
    m_statusText = text;
    update();
}

void TabItem::setCollapsed(bool collapsed)
{
    // 连接 tab 现在是品牌字标，**不再收起**——收起了就看不到程序名字，而
    // 这正是把它改成字标的理由。保留这个方法是因为 TabBar 仍在调用它；
    // 状态存着但不再影响绘制和宽度。
    Q_UNUSED(collapsed);
}

void TabItem::setClosable(bool closable)
{
    m_closable = closable;
    update();
}

QRect TabItem::closeIconRect() const
{
    return QRect(width() - kHPad() - kCloseSize, (height() - kCloseSize) / 2, kCloseSize, kCloseSize);
}

QSize TabItem::sizeHint() const
{
    if (m_kind == Kind::Connection) {
        // 宽度跟着字标实际渲染宽度走，不用写死的常量——换了界面字体或者开了
        // 缩放之后，写死的宽度会把字裁掉。
        const QFontMetrics fm(theme::brandFont(13, QFont::Bold));
        const int content = kHPad() * 2 + kBrandIconSize + kBrandGap
                            + fm.horizontalAdvance(QStringLiteral("TATOTERM"));
        return QSize(qMax(theme::kConnectionTabWidth, content), theme::kTopBarHeight);
    }
    // Session：按文字内容估一个宽度，clamp 到 min/max 之间。尺寸标注 4a 里
    // "超出后等比压缩并省略中段文字"是多个 tab 联动的整体布局算法，属于
    // 视觉打磨项；Phase 0 先用单个 tab 自己 clamp + elide，够用。
    // 用**加粗**字体量标题：激活时标题是粗体，用常规体量出来的宽度会比实际
    // 窄一点，刚好卡在省略边缘的标题在切到激活那一下就被截了。宽度稳定，
    // tab 激活/失活时也不会左右跳。
    QFont titleFont = font();
    titleFont.setBold(true);
    const QFontMetrics fm(titleFont);
    int content = kHPad() * 2 + fm.horizontalAdvance(m_protocolCode) + kGap() +
                  (m_osId.isEmpty() ? 0 : kOsIconSize + kGap()) + fm.horizontalAdvance(m_title) + kGap() + 14;
    content = qBound(theme::kSessionTabMinWidth, content, theme::kSessionTabMaxWidth);
    return QSize(content, theme::kTopBarHeight);
}

void TabItem::mousePressEvent(QMouseEvent *event)
{
    m_previewTimer->stop();
    emit previewHideRequested();
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    if (m_kind == Kind::Session && m_closable && (m_active || m_hovered) &&
        closeIconRect().contains(event->position().toPoint())) {
        emit closeRequested();
        return;
    }
    emit activated();
}

void TabItem::enterEvent(QEnterEvent *event)
{
    Q_UNUSED(event);
    m_hovered = true;
    m_previewTimer->start();
    update();
}

void TabItem::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    m_hovered = false;
    m_previewTimer->stop();
    emit previewHideRequested();
    update();
}

void TabItem::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const QRect r = rect();

    if (m_active) {
        p.fillRect(r, theme::bg());
        // 顶部 2px accent 实线——激活标识(尺寸标注 4a "02 tab 细节")。
        p.fillRect(QRect(r.left(), r.top(), r.width(), 2), theme::accent());
        p.setPen(QPen(theme::dividerColor(), 1));
        p.drawLine(r.left(), r.top(), r.left(), r.bottom());
        p.drawLine(r.right(), r.top(), r.right(), r.bottom());
    } else {
        if (m_hovered)
            p.fillRect(r, theme::textAlpha(4));
        p.setPen(QPen(theme::dividerColor(), 1));
        p.drawLine(r.right(), r.top(), r.right(), r.bottom());
    }

    // 非激活 tab 整体降到 62% 不透明度(尺寸标注："非激活 opacity 0.62")。
    const qreal contentOpacity = m_active ? 1.0 : 0.62;
    const int midY = r.height() / 2;

    if (m_kind == Kind::Connection) {
        // 品牌字标。原来这里画的是两个小方块当图标 + "连接"两个字，非激活时
        // 还会收起成"只剩图标"。改成**始终显示全大写的 TATOTERM**：
        //   - 这个 tab 装的不只是连接，还有知识库、团队，叫"连接"名不副实；
        //   - 主界面上本来没有任何地方写着程序叫什么，这里正好承担字标。
        // 因为要一直当字标用，**不再有收起态**——收起了就看不到名字，那这次
        // 改动的意义就没了。
        p.setOpacity(contentOpacity);
        // 字标固定用 Barlow Condensed(theme::brandFont())，不跟"界面字体"设置、也不跟
        // 平台默认字体走：Windows 上默认界面字体是系统字体(Segoe UI)，字标仍保持设计稿
        // 的样子。上面 sizeHint() 量宽度用的是同一个字体，两边必须一致，否则字会被裁。
        QFont f = theme::brandFont(13, QFont::Bold);
        p.setFont(f);
        p.setPen(theme::text());
        const QFontMetrics fm(f);
        const QString brand = QStringLiteral("TATOTERM");
        const int textWidth = fm.horizontalAdvance(brand);
        const int total = kBrandIconSize + kBrandGap + textWidth;
        const int x = (r.width() - total) / 2;
        static const QIcon brandIcon(QStringLiteral(":/icons/16.png"));
        const QPixmap brandPixmap =
            brandIcon.pixmap(QSize(kBrandIconSize, kBrandIconSize), devicePixelRatioF());
        if (!brandPixmap.isNull()) {
            p.drawPixmap(QRect(x, (r.height() - kBrandIconSize) / 2, kBrandIconSize, kBrandIconSize),
                         brandPixmap);
        }
        p.drawText(QRect(x + kBrandIconSize + kBrandGap, 0, textWidth + 2, r.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, brand);
        p.setOpacity(1.0);
        return;
    }

    // Session kind：协议码(mono，小写字号) + 标题(elide) + 状态点/文字 + 关闭。
    p.setOpacity(contentOpacity);

    int x = kHPad();
    QFont protoFont = theme::monoFont(8);
    p.setFont(protoFont);
    p.setPen(m_active ? theme::accent700() : theme::text());
    const QFontMetrics protoFm(protoFont);
    const QString protoUpper = m_protocolCode.toUpper();
    const int protoWidth = protoFm.horizontalAdvance(protoUpper);
    p.drawText(QRect(x, 0, protoWidth, r.height()), Qt::AlignVCenter | Qt::AlignLeft, protoUpper);
    x += protoWidth + kGap();

    // 发行版图标夹在协议码和标题中间——协议标识仍在最前面（用户明确要保留），
    // 图标是自己画的，跟着 contentOpacity 一起变淡，不需要单独处理非激活态。
    if (!m_osId.isEmpty()) {
        const QIcon icon = osicons::forOsId(m_osId, theme::text(), kOsIconSize);
        const QPixmap pixmap = icon.pixmap(QSize(kOsIconSize, kOsIconSize), devicePixelRatioF());
        if (!pixmap.isNull()) {
            p.drawPixmap(QRect(x, (r.height() - kOsIconSize) / 2, kOsIconSize, kOsIconSize), pixmap);
        }
        x += kOsIconSize + kGap();
    }

    const bool showClose = m_closable && (m_active || m_hovered);
    const int trailingReserve = showClose ? (kCloseSize + kGap()) : (kGap() + 10);
    const int titleMaxWidth = qMax(10, r.width() - x - trailingReserve - kHPad());

    QFont titleFont = font();
    titleFont.setBold(m_active);
    p.setFont(titleFont);
    p.setPen(theme::text());
    const QFontMetrics titleFm(titleFont);
    const QString elided = titleFm.elidedText(m_title, Qt::ElideMiddle, titleMaxWidth);
    p.drawText(QRect(x, 0, titleMaxWidth, r.height()), Qt::AlignVCenter | Qt::AlignLeft, elided);
    x += titleFm.horizontalAdvance(elided) + kGap();

    // 状态指示和关闭按钮不跟随 62% 的整体降透明度——即使 tab 未激活，
    // "有输出"/"重连中"这类信息也要保持可读(见交互规格 02 "后台 tab 有
    // 输出"一条)。
    p.setOpacity(1.0);
    if (!m_statusText.isEmpty()) {
        QFont statusFont = theme::monoFont(8);
        p.setFont(statusFont);
        p.setPen(theme::accent700());
        p.drawText(QRect(x, 0, r.width() - x - kHPad(), r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   m_statusText);
    } else if (m_connected) {
        p.setPen(Qt::NoPen);
        p.setBrush(theme::accent());
        p.drawEllipse(QPoint(x + 3, midY), 3, 3);
    }

    if (showClose) {
        // 自绘 ✕：Barlow Condensed 在 9pt 下这个字符栅格化得很淡，而且
        // 非激活窗口时文字色还会按 Inactive 调色板组走。两条线跟窗口控制
        // 按钮同一套画法。
        const QRect closeRect = closeIconRect();
        const QPoint center = closeRect.center();
        const int arm = 4;
        p.setPen(QPen(m_active || m_hovered ? theme::text() : theme::textAlpha(70), 1.2,
                      Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(center.x() - arm, center.y() - arm), QPointF(center.x() + arm, center.y() + arm));
        p.drawLine(QPointF(center.x() + arm, center.y() - arm), QPointF(center.x() - arm, center.y() + arm));
    }
}
