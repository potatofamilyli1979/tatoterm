// 无边框窗口的 1px 发线边框：机制复现 + 真窗口四边回归断言。
//
// 背景：用户反馈"主窗口和弹窗都该有边线 + 阴影，现在只有阴影，跟别的窗口重叠
// 时边界看不清"；以前试着加过边线，右边缘和下边缘总是显示不出来，"似乎吃掉了
// 3-4 像素"。
//
// 这个测试分两半：
//
//   A. 合成探针——把窗口结构照抄一遍（顶层透明窗口 + 边距 → shell 挂
//      QGraphicsDropShadowEffect 也不行——它在 Wayland/KDE 下压根不会出现在屏幕
//      上）→ card），用四种画法各画一次 1px 边框，逐边数那 1px 还剩多少。
//      那 1px 活下来多少。它钉住的是"边框画在哪一层"这件事：
//        画在顶层窗口上          -> 右/下整条被 card 盖掉（当年那个现象）
//        画在 card 自己 paintEvent 里 -> 会被铺到边缘的子控件(TopBar 等)盖掉一段
//        画在 card 内、比内容更晚画的一层 -> 四边满格（现在 app/blueprintframe.h 的做法）
//
//   B. 真窗口断言——真 FramelessDialog 与真 SessionWindow，抓图后逐边检查那 1px
//      是不是真的连到两头。这是回归测试本体：以后谁把边框挪到别的层、或者在
//      card 里加了盖住边缘的控件，这里会红。
//
// 发线色的判定不写死数值：theme::dividerColor() 是"text 16%"，叠在下层颜色上，
// 所以按同样公式算出"这一像素应该长什么样"，再跟实际像素比（容差 10）。下层
// 颜色取该像素向卡片内部 3 个设备像素处的像素（同一条边上通常还是同一个控件的
// 底色；DPR=2 时边框自己占 2 个设备像素，所以内移 3 已经越过边框）。
//
// 跑法（DPR 不同、取整行为不同，四种都跑）：
//   tools/build_against_app.sh tools/unit-tests/window_border.cpp /tmp/window_border
//   QT_QPA_PLATFORM=offscreen XDG_DATA_HOME=/tmp/wb-data /tmp/window_border
//   QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.25 XDG_DATA_HOME=/tmp/wb-data /tmp/window_border
//   QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5  XDG_DATA_HOME=/tmp/wb-data /tmp/window_border
//   QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2    XDG_DATA_HOME=/tmp/wb-data /tmp/window_border
#include <QApplication>
#include <QImage>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <cmath>
#include <cstdio>
#include <functional>

#include "app/blueprintframe.h"
#include "app/framelessdialog.h"
#include "app/sessionwindow.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "style/cjkfontnormalizer.h"
#include "style/theme.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    if (!ok)
        ++g_failures;
    std::printf("[%s] %s\n", ok ? "通过" : "失败", qUtf8Printable(what));
}

// ── 边框像素判定 ─────────────────────────────────────────────────────────

// 探针用的绿色边框
static bool isProbeGreen(const QColor &c)
{
    return c.alpha() > 40 && c.green() > c.red() + 40 && c.green() > c.blue() + 40;
}

static bool colorClose(const QColor &a, const QColor &b, int tol = 10)
{
    return std::abs(a.red() - b.red()) <= tol && std::abs(a.green() - b.green()) <= tol
           && std::abs(a.blue() - b.blue()) <= tol;
}

// "1px 发线"= dividerColor() 叠在下层颜色上的结果
static QColor hairlineOver(const QColor &inner)
{
    const QColor line = theme::dividerColor();
    const qreal a = line.alphaF();
    return QColor(int(std::lround(a * line.red() + (1 - a) * inner.red())),
                  int(std::lround(a * line.green() + (1 - a) * inner.green())),
                  int(std::lround(a * line.blue() + (1 - a) * inner.blue())));
}

// 判定 (x,y) 是否是一条"叠在下层色上的发线"：下层色取 (dx,dy) 方向上向内
// inset 个设备像素处的像素（dx/dy 指向卡片内部）。
static bool isHairlineAt(const QImage &img, int x, int y, int dx, int dy, int inset = 3)
{
    const QColor inner = img.pixelColor(x + dx * inset, y + dy * inset);
    return colorClose(img.pixelColor(x, y), hairlineOver(inner));
}

// ── 逐边统计 ─────────────────────────────────────────────────────────────

struct EdgeHits
{
    int top = 0;
    int bottom = 0;
    int left = 0;
    int right = 0;
    int expectH = 0;
    int expectV = 0;
};

// 四条边各有多少像素被判定成"边框"，外加一条边的期望长度（设备像素）。
// isBorder(x, y, dx, dy)：dx/dy 指向卡片内部。
static EdgeHits measureEdges(const QImage &img, const QPoint &cardTopLeft, const QSize &cardSize,
                             const std::function<bool(int, int, int, int)> &isBorder)
{
    const qreal dpr = img.devicePixelRatio();
    const int x0 = int(std::lround(cardTopLeft.x() * dpr));
    const int y0 = int(std::lround(cardTopLeft.y() * dpr));
    const int x1 = int(std::lround((cardTopLeft.x() + cardSize.width()) * dpr)) - 1;
    const int y1 = int(std::lround((cardTopLeft.y() + cardSize.height()) * dpr)) - 1;

    EdgeHits hits;
    hits.expectH = x1 - x0 + 1;
    hits.expectV = y1 - y0 + 1;
    for (int x = x0; x <= x1; ++x) {
        if (isBorder(x, y0, 0, +1))
            ++hits.top;
        if (isBorder(x, y1, 0, -1))
            ++hits.bottom;
    }
    for (int y = y0; y <= y1; ++y) {
        if (isBorder(x0, y, +1, 0))
            ++hits.left;
        if (isBorder(x1, y, -1, 0))
            ++hits.right;
    }
    return hits;
}

// 抓图 + 阴影自检：卡片之外还有多少非全透明像素（有 -> 窗口投影真的画出来了）。
// **这条不能用来证明"屏幕上也有阴影"**：早先用 QGraphicsDropShadowEffect 时离屏
// grab 里有、真实合成里没有（KDE/Wayland 实测）。
// 另外注意：KDE 下"窗口外那圈"很可能是 Kvantum 之类的 QStyle 画的，本地从终端跑
// （style=Breeze）重现不出来，见 theme.h 里 kWindowShadowMargin 的注释。
static QImage grabWindow(QWidget *w, const QPoint &cardTopLeft, const QSize &cardSize)
{
    const QImage img = w->grab().toImage();
    const qreal dpr = img.devicePixelRatio();
    const int x0 = int(std::lround(cardTopLeft.x() * dpr));
    const int y0 = int(std::lround(cardTopLeft.y() * dpr));
    const int x1 = int(std::lround((cardTopLeft.x() + cardSize.width()) * dpr)) - 1;
    const int y1 = int(std::lround((cardTopLeft.y() + cardSize.height()) * dpr)) - 1;
    int shadowPixels = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            if (x >= x0 && x <= x1 && y >= y0 && y <= y1)
                continue;
            if (img.pixelColor(x, y).alpha() > 3)
                ++shadowPixels;
        }
    }
    std::printf("  图 %dx%d 设备像素，DPR=%.2f，卡片外非全透明像素 %d（%s）\n", img.width(), img.height(),
                dpr, shadowPixels, shadowPixels > 0 ? "阴影生效" : "!! 阴影没生效，结论不可信 !!");
    return img;
}

static void reportHits(const EdgeHits &h)
{
    std::printf("  上 %d/%d  下 %d/%d  左 %d/%d  右 %d/%d\n", h.top, h.expectH, h.bottom, h.expectH,
                h.left, h.expectV, h.right, h.expectV);
}

// ── A. 合成探针 ──────────────────────────────────────────────────────────

static const QColor kProbeBorder(0x00, 0xcc, 0x00);

class ProbeCard : public QWidget
{
public:
    explicit ProbeCard(QWidget *parent, bool paintBorder)
        : QWidget(parent), m_paintBorder(paintBorder)
    {
        setAttribute(Qt::WA_StyledBackground, true);
        setObjectName(QStringLiteral("ProbeCard"));
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QWidget::paintEvent(event); // QSS 背景先画
        if (!m_paintBorder)
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(kProbeBorder, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }

private:
    bool m_paintBorder = false;
};

// 卡片里铺到边缘的“内容”——用 TopBar 那种不透明底模拟，专门用来暴露
// “画在 card 自己身上会被子控件盖住”这条。用 QPalette 填色而不是样式表：
// 子控件自带样式表会改变父级样式表的解析路径，那是另一个变量，不混进来。
class ProbeContent : public QWidget
{
public:
    explicit ProbeContent(QWidget *parent) : QWidget(parent)
    {
        setAutoFillBackground(true);
        QPalette pal = palette();
        pal.setColor(QPalette::Window, QColor(0x22, 0x44, 0xcc));
        setPalette(pal);
    }
};

// 覆盖层：铺满卡片、置顶、只画那 1px 的透明件——结构与 app/blueprintframe.h
// 里的 BorderLayer 相同。真类本身在 B 部分断言，这里只在探针里做一个对照。
// 鼠标穿透，不画背景。
class ProbeBorderLayer : public QWidget
{
public:
    explicit ProbeBorderLayer(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
    }

    // 覆盖层必须自己跟着卡片尺寸走（不在布局里，得手动同步）——真类
    // (BlueprintFrame) 是在 resizeEvent() 里做的同一件事。
    void followParent() { setGeometry(parentWidget()->rect()); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(kProbeBorder, 1));
        p.setBrush(Qt::NoBrush);
        // 与 theme::paintHairlineBorder() 同一套坐标：半像素内缩，线正好占满
        // 最外 1 个逻辑像素。用整数 QRect 的 adjusted(0,0,-1,-1) 写法时，
        // DPR>1 下右/下两条线会被向内挤一个设备像素（卡片最外那个设备像素
        // 留白）——这正是"右边缘和下边缘看不见"的第二个原因。
        p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    }
};

class ProbeWindow : public QWidget
{
public:
    enum Mode { QssBorder, CardPaint, ContentOverlay, TopPaint, TopPaintMapped };

    explicit ProbeWindow(Mode mode) : QWidget(nullptr), m_mode(mode)
    {
        setWindowFlag(Qt::FramelessWindowHint, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        resize(400, 304);

        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(theme::kWindowShadowMargin, theme::kWindowShadowMargin,
                                  theme::kWindowShadowMargin, theme::kWindowShadowMargin);
        outer->setSpacing(0);

        auto *shell = new QWidget(this);
        outer->addWidget(shell);

        auto *shellLayout = new QVBoxLayout(shell);
        shellLayout->setContentsMargins(0, 0, 0, 0);
        shellLayout->setSpacing(0);

        m_card = new ProbeCard(shell, mode == CardPaint);
        shellLayout->addWidget(m_card);

        auto *cardLayout = new QVBoxLayout(m_card);
        cardLayout->setContentsMargins(0, 0, 0, 0);
        cardLayout->setSpacing(0);
        if (mode == QssBorder || mode == CardPaint || mode == TopPaint || mode == TopPaintMapped) {
            cardLayout->addWidget(new ProbeContent(m_card)); // 内容铺满卡片：制造"盖住边框"的条件
        } else if (mode == ContentOverlay) {
            cardLayout->addWidget(new ProbeContent(m_card));
            auto *layer = new ProbeBorderLayer(m_card);
            layer->followParent();
            layer->raise();
            m_overlay = layer;
            // 卡片尺寸由布局决定，等布局跑完再同步一次(真类在 resizeEvent 里做)
            QTimer::singleShot(0, this, [layer]() { layer->followParent(); });
        }

        QString qss = QStringLiteral("#ProbeCard { background: #cc2222; }");
        if (mode == QssBorder)
            qss = QStringLiteral("#ProbeCard { background: #cc2222; border: 1px solid #00cc00; }");
        setStyleSheet(qss);
    }

    ProbeCard *card() const { return m_card; }
    QWidget *overlay() const { return m_overlay; }

protected:
    // 画在顶层窗口（不在挂阴影的 shell 子树里）的两种写法
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        // 窗口投影：与真实窗口一致，画在外圈透明边距里（见 theme::paintWindowShadow）
        theme::paintWindowShadow(
            p, rect().adjusted(theme::kWindowShadowMargin, theme::kWindowShadowMargin,
                               -theme::kWindowShadowMargin, -theme::kWindowShadowMargin),
            theme::kWindowShadowMargin);

        if (m_mode != TopPaint && m_mode != TopPaintMapped)
            return;
        QRect r = m_card->geometry();
        if (m_mode == TopPaintMapped)
            r = QRect(m_card->mapTo(this, QPoint(0, 0)), m_card->size());
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(QPen(kProbeBorder, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(0, 0, -1, -1));
    }

private:
    Mode m_mode;
    ProbeCard *m_card = nullptr;
    QWidget *m_overlay = nullptr;
};

static EdgeHits probeHits(ProbeWindow &w)
{
    w.show();
    QApplication::processEvents();
    const QPoint cardTopLeft = w.card()->mapTo(&w, QPoint(0, 0));
    const QImage img = grabWindow(&w, cardTopLeft, w.card()->size());
    return measureEdges(img, cardTopLeft, w.card()->size(),
                        [&img](int x, int y, int, int) { return isProbeGreen(img.pixelColor(x, y)); });
}

static void runProbe()
{
    std::printf("\n=== A. 合成探针：边框画在哪一层 ===\n");

    // 画在 card 自己身上：会被铺满卡片的子控件盖掉一段（上边整条最明显）
    {
        ProbeWindow w(ProbeWindow::CardPaint);
        const EdgeHits h = probeHits(w);
        reportHits(h);
        check(h.top < h.expectH / 2, QStringLiteral("  card::paintEvent 画的边框会被铺到边缘的子控件盖住(上边丢大半)"));
    }

    // 画在顶层窗口 + 忘了算边距：右/下被 card 盖掉，只剩上/左（当年那个现象）
    {
        ProbeWindow w(ProbeWindow::TopPaint);
        const EdgeHits h = probeHits(w);
        reportHits(h);
        check(h.right < h.expectV / 4 && h.bottom < h.expectH / 4,
              QStringLiteral("  画在顶层窗口(未换算坐标)：右/下被 card 盖掉——复现当年的现象"));
    }

    // 画在顶层窗口 + 坐标正确：整条都在 card 覆盖范围内，四边全丢
    {
        ProbeWindow w(ProbeWindow::TopPaintMapped);
        const EdgeHits h = probeHits(w);
        reportHits(h);
        check(h.right < h.expectV / 4 && h.bottom < h.expectH / 4,
              QStringLiteral("  画在顶层窗口(坐标正确)：右/下同样被 card 盖掉"));
    }

    // QSS border：画在 card 自己身上，内容一铺满卡片照样被盖掉——这就是
    // "不能只靠 QSS 的 border:"这个做法的原因（留作对照）
    {
        ProbeWindow w(ProbeWindow::QssBorder);
        const EdgeHits h = probeHits(w);
        reportHits(h);
        check(h.top < h.expectH / 2 && h.bottom < h.expectH / 2,
              QStringLiteral("  QSS border 对照：内容铺满卡片时同样被盖掉"));
    }

    // 现在采用的做法：铺满卡片、置顶、比内容后画的那一层
    {
        ProbeWindow w(ProbeWindow::ContentOverlay);
        const EdgeHits h = probeHits(w);
        reportHits(h);
        // 允许 1-2 个像素的取整差（半像素对齐在非整数 DPR 下首尾会各差一点）
        const auto full = [](int hits, int expect) { return hits >= expect - 2; };
        check(full(h.top, h.expectH) && full(h.bottom, h.expectH) && full(h.left, h.expectV)
                  && full(h.right, h.expectV),
              QStringLiteral("  覆盖层（BlueprintFrame 的做法）：内容铺满卡片也四边满格"));
    }
}

// ── B. 真窗口断言 ───────────────────────────────────

// 诊断：把某条边上采样点的“实际像素 / 底层像素 / 期望像素”打出来
// (TATOTERM_BORDER_DEBUG=1 时开)。命中率不够时看它就是最快的定位方式。
static void dumpSample(const QImage &img, const char *label, int x, int y, int dx, int dy)
{
    const QColor actual = img.pixelColor(x, y);
    const QColor inner = img.pixelColor(x + dx * 3, y + dy * 3);
    const QColor expect = hairlineOver(inner);
    std::printf("    %s (%d,%d) 实际=#%02x%02x%02x 底层=#%02x%02x%02x 期望=#%02x%02x%02x\n", label, x, y,
                actual.red(), actual.green(), actual.blue(), inner.red(), inner.green(), inner.blue(),
                expect.red(), expect.green(), expect.blue());
}

static void checkRealWindow(const char *name, QWidget *w, QWidget *card)
{
    w->show();
    QApplication::processEvents();

    const QPoint cardTopLeft = card->mapTo(w, QPoint(0, 0));
    const QSize cardSize = card->size();
    const QImage img = grabWindow(w, cardTopLeft, cardSize);

    if (qEnvironmentVariableIsSet("TATOTERM_BORDER_DEBUG")) {
        if (auto *layer = card->findChild<QWidget *>(QStringLiteral("BlueprintBorderLayer")))
            std::printf("    card=%dx%d  边框层=%dx%d@(%d,%d) 可见=%d 最上=%d\n", cardSize.width(),
                        cardSize.height(), layer->width(), layer->height(), layer->x(), layer->y(),
                        layer->isVisible() ? 1 : 0,
                        card->children().constLast() == layer ? 1 : 0);
        const qreal dpr = img.devicePixelRatio();
        const int x0 = int(std::lround(cardTopLeft.x() * dpr));
        const int y0 = int(std::lround(cardTopLeft.y() * dpr));
        const int x1 = int(std::lround((cardTopLeft.x() + cardSize.width()) * dpr)) - 1;
        const int y1 = int(std::lround((cardTopLeft.y() + cardSize.height()) * dpr)) - 1;
        const int xm = (x0 + x1) / 2;
        const int ym = (y0 + y1) / 2;
        dumpSample(img, "上", xm, y0, 0, +1);
        dumpSample(img, "下", xm, y1, 0, -1);
        dumpSample(img, "左", x0, ym, +1, 0);
        dumpSample(img, "右", x1, ym, -1, 0);
    }

    // 真窗口的发线：dividerColor() 叠在下层色上（下层色取向内 3 设备像素处）
    const EdgeHits h = measureEdges(img, cardTopLeft, cardSize, [&img](int x, int y, int dx, int dy) {
        return isHairlineAt(img, x, y, dx, dy);
    });
    reportHits(h);

    const auto pass = [](int hits, int expect) { return hits >= int(expect * 0.8); };
    check(pass(h.top, h.expectH) && pass(h.bottom, h.expectH) && pass(h.left, h.expectV)
              && pass(h.right, h.expectV),
          QStringLiteral("%1：四条边都画出来了（命中率 ≥ 80%）").arg(QString::fromUtf8(name)));
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    // 与 settings_layout.cpp 同一套初始化：不加载真实 QSS/字体，量到的就不是
    // 真实观感下的东西（卡片底色 #sessionWindowCard 就来自 QSS）。
    theme::registerBundledFonts();
    theme::normalizeCjkFontWidth();
    theme::watchColorScheme(app);
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);

    runProbe();

    std::printf("\n=== B. 真窗口 ===\n");

    {
        FramelessDialog dlg;
        dlg.setWindowTitle(QStringLiteral("边框测试"));
        dlg.resize(420, 300);
        auto *card = dlg.findChild<BlueprintFrame *>();
        check(card != nullptr, QStringLiteral("FramelessDialog 的卡片用的是 BlueprintFrame"));
        if (card != nullptr)
            checkRealWindow("FramelessDialog", &dlg, card);
    }

    {
        ProfileStore profileStore;
        CredentialStore credentials;
        TrustStore trustStore;
        SyncClient syncClient(&profileStore, &credentials);
        SessionWindow win(&profileStore, &credentials, &trustStore, &syncClient);
        auto *card = win.findChild<BlueprintFrame *>();
        check(card != nullptr, QStringLiteral("SessionWindow 的卡片用的是 BlueprintFrame"));
        if (card != nullptr)
            checkRealWindow("SessionWindow", &win, card);
        win.close();
        QApplication::processEvents();
    }

    std::printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
