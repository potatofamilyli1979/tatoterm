#include "style/theme.h"

#include <QApplication>
#include <QFile>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QRect>
#include <QStyle>
#include <QWidget>

#include "style/colorschemewatcher.h"

namespace theme
{

namespace
{
// 一个进程只需要一份——applyBasePalette()/applyStyleSheet() 都要跟着系统
// 深浅色变化重新走一遍，两边共用同一个 watcher 实例，不用各自查一遍
// portal。函数局部 static，线程安全的一次性初始化(单线程 GUI 场景下这个
// 保证用不上，但也没坏处)，生命周期跟 app 走(parent 设成 &app)。
ColorSchemeWatcher &sharedColorSchemeWatcher(QApplication &app)
{
    static ColorSchemeWatcher *watcher = new ColorSchemeWatcher(&app);
    return *watcher;
}

// bg()/surface()/text() 读的全局状态——只有 watchColorScheme() 的
// darkChanged 回调会写它，默认浅色(跟 ColorSchemeWatcher 的默认值一致，
// 进程刚起来、watchColorScheme() 还没调用之前不会是错的深浅状态)。
bool &darkModeFlag()
{
    static bool dark = false;
    return dark;
}
} // namespace

QColor bg() { return darkModeFlag() ? QColor(0x17, 0x19, 0x1a) : QColor(0xf2, 0xf2, 0xf3); }
QColor surface() { return darkModeFlag() ? QColor(0x1f, 0x21, 0x23) : QColor(0xe9, 0xe9, 0xea); }
QColor text() { return darkModeFlag() ? QColor(0xe9, 0xe9, 0xea) : QColor(0x1d, 0x1f, 0x20); }

QColor textAlpha(int percent)
{
    QColor c = text();
    c.setAlpha(qBound(0, percent, 100) * 255 / 100);
    return c;
}

QColor dividerColor()
{
    return textAlpha(16);
}

QColor tableRuleColor()
{
    return textAlpha(8);
}

QString cssRgba(const QColor &color)
{
    // alpha 用 0-255 整数(color.alpha())，不是 color.alphaF() 的 0-1
    // 浮点数——Qt QSS 的 rgba() 函数规定四个分量都是 0-255 整数(跟 CSS3
    // 网页标准的 rgba() 用 0-1 表示 alpha 不是一回事)。之前这里用
    // alphaF()，生成的是"rgba(29,31,32,0.160)"这种值，Qt 的 QSS 解析器
    // 认不出小数形式的 alpha，整条颜色声明会被静默忽略(不报错，只是这个
    // border/背景色不画)——之前调试 HostListView 选中行高亮时，怀疑过是
    // "GNOME 下某些 QStyle 走 GTK 集成绘制、绕过了 item 级别 QSS"，那其实
    // 是误诊，真正原因就是这个；用 QPalette 做的那份兜底不用撤，但那次没
    // 找到真正病根。
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

QFont monoFont(int pointSize)
{
    QFont f(QStringList{QStringLiteral("IBM Plex Mono"), QStringLiteral("Consolas"),
                         QStringLiteral("DejaVu Sans Mono"), QStringLiteral("Menlo")},
            pointSize);
    f.setStyleHint(QFont::Monospace);
    return f;
}

QFont headingFont(int pointSize, int weight)
{
    QFont f(QStringList{QStringLiteral("Barlow Condensed"), QStringLiteral("Barlow"),
                         QStringLiteral("Arial Narrow")},
            pointSize);
    f.setWeight(QFont::Weight(weight));
    return f;
}

void paintBlueprintFrame(QPainter &painter, const QRect &rect)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);

    painter.setPen(QPen(dividerColor(), 1));
    painter.setBrush(Qt::NoBrush);
    // QRect::adjusted(0,0,-1,-1)：drawRect 用 1px 画笔时右/下边会画到
    // rect.right()+1/rect.bottom()+1，收一像素避免边框比预期粗一圈。
    painter.drawRect(rect.adjusted(0, 0, -1, -1));

    // 四角注册标记——对应 styles.css .corner：11x11 标记，中心分别落在
    // 矩形四角向外 -6px 处，由竖线(标记内 x=5)和横线(标记内 y=5)十字组成。
    const QColor markColor = textAlpha(55);
    painter.setPen(QPen(markColor, 1));
    constexpr int kMarkSize = 11;
    constexpr int kMarkOffset = 6; // 标记左上角相对矩形角点的偏移(向外)
    constexpr int kCross = 5;      // 十字交叉点在标记内的坐标

    const QPoint corners[4] = {
        rect.topLeft() + QPoint(-kMarkOffset, -kMarkOffset),
        QPoint(rect.right() - kMarkSize + kMarkOffset + 1, rect.top() - kMarkOffset),
        QPoint(rect.left() - kMarkOffset, rect.bottom() - kMarkSize + kMarkOffset + 1),
        QPoint(rect.right() - kMarkSize + kMarkOffset + 1, rect.bottom() - kMarkSize + kMarkOffset + 1),
    };
    for (const QPoint &origin : corners) {
        painter.drawLine(origin.x() + kCross, origin.y(), origin.x() + kCross, origin.y() + kMarkSize);
        painter.drawLine(origin.x(), origin.y() + kCross, origin.x() + kMarkSize, origin.y() + kCross);
    }

    painter.restore();
}

void styleButton(QPushButton *button, ButtonVariant variant)
{
    // 不再自己拼 QSS 字符串——assets/qss/tatoterm-light.qss 里
    // QPushButton[variant="..."] 那几条全局规则才是真正生效的样式，这里
    // 只负责设属性 + 触发 repolish。Secondary 对应"不设这个属性"(QSS
    // 注释里写的"默认（不设）即次要按钮")，所以传空 QVariant 清掉它，
    // 不能漏了这一步，否则从 Primary/Ghost 切回 Secondary 的按钮会卡在
    // 上一次设的属性值上。
    switch (variant) {
    case ButtonVariant::Primary:
        button->setProperty("variant", QStringLiteral("primary"));
        break;
    case ButtonVariant::Ghost:
        button->setProperty("variant", QStringLiteral("ghost"));
        break;
    case ButtonVariant::Secondary:
        button->setProperty("variant", QVariant());
        break;
    }
    button->setCursor(Qt::PointingHandCursor);
    button->style()->unpolish(button);
    button->style()->polish(button);
}

QIcon appIcon()
{
    QIcon icon;
    // 挨个加进同一个 QIcon 里，不是只加一张再指望 Qt 自动缩放——Qt 会在
    // addFile() 提供的这些尺寸里选最合适的那张来源，缩放质量比拿一张
    // 尺寸临时缩要好，尤其是这种方角、细线条的图标，缩放模糊会很明显。
    for (int size : {16, 22, 24, 32, 48, 64, 128, 256}) {
        icon.addFile(QStringLiteral(":/icons/%1.png").arg(size), QSize(size, size));
    }
    return icon;
}

void applyBasePalette(QApplication &app)
{
    // bg()/surface()/text() 自己就是跟着深浅色变的(见上面 darkModeFlag()
    // 那几个函数)，这里不用再自己判断一遍 dark/light 分两条路径——前提是
    // main.cpp 得先调 watchColorScheme() 再调这个函数，darkModeFlag() 才
    // 已经是正确的初始值，见 theme.h 里 watchColorScheme() 的注释。
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(app);
    const auto rebuild = [&app]() {
        QPalette palette = app.palette();
        palette.setColor(QPalette::Window, bg());
        palette.setColor(QPalette::WindowText, text());
        palette.setColor(QPalette::Base, surface());
        palette.setColor(QPalette::AlternateBase, bg());
        palette.setColor(QPalette::Text, text());
        palette.setColor(QPalette::Button, surface());
        palette.setColor(QPalette::ButtonText, text());
        palette.setColor(QPalette::ToolTipBase, surface());
        palette.setColor(QPalette::ToolTipText, text());
        palette.setColor(QPalette::Highlight, accent());
        palette.setColor(QPalette::HighlightedText, bg());
        app.setPalette(palette);
    };
    rebuild();
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, &app, [rebuild](bool) { rebuild(); });
}

namespace
{
QString readResourceFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(f.readAll());
}
} // namespace

void applyStyleSheet(QApplication &app)
{
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(app);
    const auto rebuild = [&app, &watcher]() {
        QString qss = readResourceFile(QStringLiteral(":/qss/tatoterm-light.qss"));
        if (watcher.isDark())
            qss += readResourceFile(QStringLiteral(":/qss/tatoterm-dark.qss"));
        app.setStyleSheet(qss);
    };
    rebuild();
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, &app, [rebuild](bool) { rebuild(); });
}

void watchColorScheme(QApplication &app)
{
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(app);
    darkModeFlag() = watcher.isDark();
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, &app, [](bool dark) {
        darkModeFlag() = dark;
        // 自绘控件(TabItem/HoverRowDelegate/FilterRow 等)在 paintEvent 里
        // 直接调 bg()/text() 之类的函数，它们自己不知道这几个函数的返回值
        // 变了——挨个 update() 一遍逼它们用新颜色重画，笨但可靠，桌面应用
        // 这点 widget 数量谈不上性能问题。
        const auto widgets = QApplication::allWidgets();
        for (QWidget *w : widgets)
            w->update();
    });
}

void styleDynamic(QWidget *widget, std::function<void()> apply)
{
    apply();
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(*qApp);
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, widget, [apply](bool) { apply(); });
}

} // namespace theme
