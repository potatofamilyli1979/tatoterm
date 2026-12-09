#include "style/theme.h"

#include <QApplication>
#include <QFile>
#include <QFontInfo>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QRect>
#include <QRegularExpression>
#include <QFontDatabase>
#include <QSettings>
#include <QTimer>
#include <QStyle>
#include <QWidget>

#include <cmath>

#include "style/cjkfontnormalizer.h"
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

// 用户显式覆盖("system"/"light"/"dark")，懒加载自 QSettings 的
// appearance/colorScheme 键——第一次访问时读一遍磁盘，之后就是内存缓存
// (跟 darkModeFlag() 一样是进程内单份状态)。main.cpp 已经在调
// watchColorScheme() 之前设过 setOrganizationName()/setApplicationName()，
// 这里默认构造的 QSettings 能定位到正确的配置文件。
QString &colorSchemeOverrideFlag()
{
    static QString mode = QSettings().value(QStringLiteral("appearance/colorScheme"), QStringLiteral("system"))
                               .toString();
    return mode;
}

// darkModeFlag() 的"有效值"——覆盖是 light/dark 时直接决定，跟系统实际深浅色
// 无关(验收要求"系统是深色、手动选浅色，界面应该变浅色")；覆盖是 system
// (或者是任何非法值，按 system 兜底)时才用真实系统值。
bool effectiveDark(bool systemDark)
{
    const QString mode = colorSchemeOverrideFlag();
    if (mode == QStringLiteral("light"))
        return false;
    if (mode == QStringLiteral("dark") || mode == QStringLiteral("high-contrast"))
        return true;
    return systemDark;
}

// 缩放——跟 colorSchemeOverrideFlag() 一样懒加载自 QSettings，但不需要
// 广播信号：设置页明确写了"改动后需重启应用"，下次启动时这个函数第一次
// 被调用，自然会读到新写进去的值，不需要在运行时通知谁重新算一遍。
int &zoomPercentFlag()
{
    static int percent = [] {
        const int stored = QSettings().value(QStringLiteral("appearance/zoom"), 100).toInt();
        return (stored == 90 || stored == 100 || stored == 110 || stored == 125) ? stored : 100;
    }();
    return percent;
}

double zoomFactor()
{
    return zoomPercentFlag() / 100.0;
}

// 同样懒加载缓存——headingFont() 跟 zoomFactor() 一样在每次 QFont 构造时
// 都会被调用，缓存掉重复的 QSettings 读取。
// Windows 上内置中文字体只注册了去掉 "Compressed" 的副本(见 registerBundledFonts())，
// "Glow Sans SC Compressed"/"未来荧黑 Compressed" 这两个族名在字体数据库里已经不存在。
// 以前存下来的设置(或者从 Linux 那边带过来的配置)按去掉后缀的名字用，不然这个选择
// 会悄悄落空、退回兜底。只认这两个名字，不碰用户系统里别的 "... Compressed" 字体。
QString canonicalFontFamily(const QString &family)
{
#ifdef Q_OS_WIN
    static const QString kSuffix = QStringLiteral(" Compressed");
    if (family == QStringLiteral("Glow Sans SC Compressed") || family == QStringLiteral("未来荧黑 Compressed"))
        return family.left(family.size() - kSuffix.size());
#endif
    return family;
}

QString &uiHeadingFontFamilyFlag()
{
    static QString family = canonicalFontFamily(
        QSettings().value(QStringLiteral("appearance/headingFontFamily")).toString().trimmed());
    return family;
}

QString &uiCjkFontFamilyFlag()
{
    static QString family =
        canonicalFontFamily(QSettings().value(QStringLiteral("appearance/cjkFontFamily")).toString().trimmed());
    return family;
}

// 实际生效的界面字体/中文字体：设置里选过的优先，否则平台默认(见
// platformDefaultUiFontFamily() 的注释；Linux 上平台默认是空，行为跟以前一样)。
QString effectiveHeadingFontFamily()
{
    const QString chosen = uiHeadingFontFamilyFlag();
    return chosen.isEmpty() ? platformDefaultUiFontFamily() : chosen;
}

QString effectiveCjkFontFamily()
{
    const QString chosen = uiCjkFontFamilyFlag();
    return chosen.isEmpty() ? platformDefaultCjkFontFamily() : chosen;
}

// 同上，设置页"外观 · 文档字体"(知识库文档普通模式/源码模式共用的字体)。
QString &uiDocumentFontFamilyFlag()
{
    static QString family =
        QSettings().value(QStringLiteral("appearance/documentFontFamily")).toString().trimmed();
    return family;
}

// 内置中文字体的族名——registerBundledFonts() 里按“Qt 实际认出来的族名”填。
// 不写死字符串：这款字体的 name 表里 family(1) 是 "Glow Sans SC Compressed"、
// typographic family(16) 是 "Glow Sans SC"，Qt 用的是后者（实测），写死容易写错。
QString &bundledCjkFamilyFlag()
{
    static QString family;
    return family;
}
} // namespace

void registerBundledFonts()
{
    // Barlow Condensed 基本不会预装。不注册的话 headingFont()/QSS 里的
    // "Barlow Condensed" 全都匹配不上，一路退到候选族——设计稿的字宽/字重
    // 关系就没了。随包分发 + 启动注册，不依赖系统装没装。
    static const char *kFiles[] = {
        ":/fonts/BarlowCondensed-Regular.ttf",
        ":/fonts/BarlowCondensed-Medium.ttf",
        ":/fonts/BarlowCondensed-SemiBold.ttf",
        ":/fonts/BarlowCondensed-Bold.ttf",
        // 等宽字体：地址/端口/计时这类技术字段用。以前不随包，三平台各自回退到
        // Consolas / DejaVu Sans Mono / Menlo，同一份界面字形不一致。
        ":/fonts/IBMPlexMono-Regular.ttf",
        ":/fonts/IBMPlexMono-Medium.ttf",
        ":/fonts/IBMPlexMono-SemiBold.ttf",
        ":/fonts/IBMPlexMono-Bold.ttf",
    };
    for (const char *file : kFiles) {
        if (QFontDatabase::addApplicationFont(QString::fromLatin1(file)) < 0)
            qWarning() << "[theme] 内置字体注册失败:" << file;
    }

    // 中文字体（未来荧黑 / Glow Sans SC 压缩体）同样随包分发：发行版基本都不会
    // 预装它，而它决定了**整个界面的汉字观感**——中文在 QSS 里是当回退族用
    // 的，用户没在“外观 · 中文字体”里选的时候就走这一款（见
    // applyFontFamilyOverride() 与 defaultCjkFontFamily()）。
    // 注意这里用 fromLatin1 不是 QStringLiteral：QStringLiteral 只吃字面量，
    // 吃不下 kCjkFontResource 这种常量名。
    // **只注册规范化过的副本，原版不进字体数据库**(所有平台)：
    //   * Linux：原版和副本都注册成应用字体时，Qt 6.8(Debian 13)回退渲染照样按原版的
    //     宽度声明横向拉伸 1.59 倍，只有副本单独注册才生效，实测数据见
    //     style/cjkfontnormalizer.cpp 文件头。
    //   * Windows：原版带着 "Glow Sans SC Compressed"/"未来荧黑 Compressed" 两个族名，
    //     DirectWrite 看到名字里的 Compressed 就按窄体处理；而且设置页字体下拉框里会列出
    //     这两个族名，选了就拿到原版、汉字又变宽。副本在 Windows 上把名字也改掉了。
    const QByteArray normalizedCjk = normalizedBundledCjkFontData();
    const int cjkId = normalizedCjk.isEmpty()
                          ? QFontDatabase::addApplicationFont(QString::fromLatin1(kCjkFontResource))
                          : QFontDatabase::addApplicationFontFromData(normalizedCjk);
    if (cjkId < 0) {
        qWarning() << "[theme] 内置中文字体注册失败:" << kCjkFontResource;
    } else {
        const QStringList families = QFontDatabase::applicationFontFamilies(cjkId);
        bundledCjkFamilyFlag() = families.value(0);
        if (families.size() > 1) {
            // 这款字体同时带 "Glow Sans SC" 和 "未来荧黑" 两套族名（中文平台/英文
            // 平台各认一个）。Qt 只会报第一个，剩下的在 QFontComboBox 里也能看到，
            // 不影响使用，但日志里记一笔方便对不上时排查。
            qInfo() << "[theme] 内置中文字体额外族名:" << families.mid(1);
        }
        if (bundledCjkFamilyFlag().isEmpty()) {
            qWarning() << "[theme] 内置中文字体没有族名（注册成功但 families() 为空？）:"
                       << kCjkFontResource;
        } else {
            qInfo() << "[theme] 内置中文字体已注册:" << bundledCjkFamilyFlag();
        }
    }
}

QString defaultCjkFontFamily()
{
    return bundledCjkFamilyFlag();
}


// kSpace1()-kSpace8()：曾经按"外观 · 信息密度"设置乘一个 densityFactor()，
// 实测哪怕 ±35% 都感知不到差异，已经把那个功能整个撤掉，见 theme.h 里
// kSpace1() 声明处的注释。现在就是包一层函数调用的字面量，数值照抄自这几个
// 常量原来的 constexpr 定义，没有变过；继续保留函数形态(而不是改回
// constexpr)是因为全项目 211 处调用点已经是 theme::kSpaceN() 函数调用
// 写法，改回常量得把这些调用点全部再动一遍，得不偿失。
int kSpace1() { return 3; }
int kSpace2() { return 7; }
int kSpace3() { return 10; }
int kSpace4() { return 14; }
int kSpace6() { return 20; }
int kSpace8() { return 27; }

bool highContrast()
{
    return colorSchemeOverrideFlag() == QStringLiteral("high-contrast");
}

QColor accent()
{
    return highContrast() ? QColor(0xff, 0xd4, 0x00) : QColor(0x59, 0x80, 0xa6);
}

QColor bg()
{
    if (highContrast())
        return QColor(0x00, 0x00, 0x00);
    return darkModeFlag() ? QColor(0x17, 0x19, 0x1a) : QColor(0xf2, 0xf2, 0xf3);
}

QColor surface()
{
    if (highContrast())
        return QColor(0x0a, 0x0a, 0x0a);
    return darkModeFlag() ? QColor(0x1f, 0x21, 0x23) : QColor(0xe9, 0xe9, 0xea);
}

QColor text()
{
    if (highContrast())
        return QColor(0xff, 0xff, 0xff);
    return darkModeFlag() ? QColor(0xe9, 0xe9, 0xea) : QColor(0x1d, 0x1f, 0x20);
}

QColor textAlpha(int percent)
{
    QColor c = text();
    c.setAlpha(qBound(0, percent, 100) * 255 / 100);
    return c;
}

QColor dividerColor()
{
    if (highContrast())
        return QColor(255, 255, 255, 160);
    return textAlpha(16);
}

QColor tableRuleColor()
{
    if (highContrast())
        return QColor(255, 255, 255, 120);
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
    QStringList families{QStringLiteral("IBM Plex Mono")};
    // 等宽字体里没有汉字。接上随包中文那款，让这几列/状态栏里的汉字跟界面用同
    // 一套字形；不接的话 Windows 落到雅黑、Linux 落到 Noto，跟其他部分对不上。
    const QString cjk = bundledCjkFamilyFlag();
    if (!cjk.isEmpty())
        families << cjk;
    families << QStringLiteral("Consolas") << QStringLiteral("DejaVu Sans Mono")
             << QStringLiteral("Menlo");
    QFont f(families, qRound((pointSize + kFontSizeStep) * zoomFactor()));
    f.setStyleHint(QFont::Monospace);
    return f;
}

QFont headingFont(int pointSize, int weight)
{
    QStringList families;
    const QString override = effectiveHeadingFontFamily();
    if (!override.isEmpty())
        families << override;
    families << QStringLiteral("Barlow Condensed") << QStringLiteral("Barlow") << QStringLiteral("Arial Narrow");
    // 中文族拼在拉丁族**后面**，让汉字按字符回退到它，拉丁字符仍然走
    // Barlow Condensed。顺序反过来的话整段文字都会用中文字体里的拉丁字形。
    // 内置那款**始终接在后面**（即使已经选了别的）：用户选过的字体后来被卸载、
    // 或者换了台机器只带走了配置没带走字体时，有它在就不至于悄悄退到 Noto。
    const QString cjk = effectiveCjkFontFamily();
    const QString bundledCjk = defaultCjkFontFamily();
    if (!cjk.isEmpty())
        families << cjk;
    if (!bundledCjk.isEmpty() && bundledCjk != cjk)
        families << bundledCjk;
    QFont f(families, qRound((pointSize + kFontSizeStep) * zoomFactor()));
    f.setWeight(QFont::Weight(weight));
    return f;
}

QFont brandFont(int pointSize, int weight)
{
    // 不看"界面字体"设置、也不接中文族：字标只有 TATOTERM 这几个拉丁字母。
    QFont f(QStringList{QStringLiteral("Barlow Condensed"), QStringLiteral("Barlow"), QStringLiteral("Arial Narrow")},
            qRound((pointSize + kFontSizeStep) * zoomFactor()));
    f.setWeight(QFont::Weight(weight));
    return f;
}

QString platformDefaultUiFontFamily()
{
    // 三平台统一到随包的 Barlow Condensed。Windows 以前默认 Segoe UI，
    // 导致同一份界面在 Windows 上比 Linux/macOS 宽、字形也不同；Barlow
    // Condensed 已经随包注册（assets/fonts），这里直接作为平台默认。
    return QStringLiteral("Barlow Condensed");
}

QString platformDefaultCjkFontFamily()
{
    // 三个平台一致：没有平台默认，汉字落到随包的 Glow Sans SC(压缩体)。
    //
    // Windows 这里以前返回 "Microsoft YaHei UI"——那是"DirectWrite 会把内置压缩体
    // 横向拉伸"还没修好时的退路：字体链里雅黑排在前面，汉字就绕开了那款字体。
    // 现在 cjkfontnormalizer 在 Windows 上会注册去掉 "Compressed" 字样、OS/2 宽度
    // 改成 Normal 的副本，实测回退渲染的宽度比从 1.61 降到 1.00(见该文件顶部的
    // 实测表)，已经没有理由再让 Windows 用一套和 Linux/macOS 不一样的中文字体。
    // 想要雅黑的用户在设置 → 外观 → 中文字体里自己选即可。
    return QString();
}

void paintHairlineBorder(QPainter &painter, const QRect &rect)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(dividerColor(), 1));
    painter.setBrush(Qt::NoBrush);
    // 用 QRectF 内缩**半个逻辑像素**画：线宽 1 逻辑像素、线中心落在 0.5 与
    // w-0.5 上，于是这条线正好占满卡片最外那 1 个逻辑像素(DPR=2 时就是 2 个
    // 设备像素)。
    //
    // **不能写 drawRect(rect().adjusted(0, 0, -1, -1))**——那是整数坐标下
    // "避免右/下边多画一像素"的老写法，它在 DPR>1 时会把右/下两条线的中心推到
    // w-1 上，整条线被向内挤一个**设备**像素，卡片最外那个设备像素留白：
    // 表现就是用户报的"右边缘和下边缘总是显示不出来"(他这台机器 DPR=2)，
    // 而且四条边都只剩 1 个设备像素宽、比预期细一半。
    // tools/unit-tests/window_border.cpp 在 DPR 1 / 1.25 / 1.5 / 2 下逐边断言这条。
    painter.drawRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5));
    painter.restore();
}

void paintBlueprintFrame(QPainter &painter, const QRect &rect)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);

    // 边框这一段与 paintHairlineBorder() 共用同一份画法(收一像素的道理见那边)。
    paintHairlineBorder(painter, rect);

    // 四角注册标记——对应 styles.css .corner：11x11 标记，中心分别落在
    // 矩形四角向外 -6px 处，由竖线(标记内 x=5)和横线(标记内 y=5)十字组成。
    // 坐标同样按半像素对齐(与上面的边框一致，高 DPR 下才不会被挤到一半)。
    const QColor markColor = textAlpha(55);
    painter.setPen(QPen(markColor, 1));
    constexpr int kMarkSize = 11;
    constexpr int kMarkOffset = 6; // 标记左上角相对矩形角点的偏移(向外)
    constexpr int kCross = 5;      // 十字交叉点在标记内的坐标
    constexpr qreal kHalf = 0.5;

    const QPoint corners[4] = {
        rect.topLeft() + QPoint(-kMarkOffset, -kMarkOffset),
        QPoint(rect.right() - kMarkSize + kMarkOffset + 1, rect.top() - kMarkOffset),
        QPoint(rect.left() - kMarkOffset, rect.bottom() - kMarkSize + kMarkOffset + 1),
        QPoint(rect.right() - kMarkSize + kMarkOffset + 1, rect.bottom() - kMarkSize + kMarkOffset + 1),
    };
    for (const QPoint &origin : corners) {
        const qreal x = origin.x() + kHalf;
        const qreal y = origin.y() + kHalf;
        painter.drawLine(QPointF(x + kCross, y), QPointF(x + kCross, y + kMarkSize));
        painter.drawLine(QPointF(x, y + kCross), QPointF(x + kMarkSize, y + kCross));
    }

    painter.restore();
}

void paintWindowShadow(QPainter &painter, const QRect &cardRect, int margin)
{
    const QColor base = shadowLgColor();
    // margin 为 0(最大化/全屏会话时外圈边距会被收掉)或者强度配成 0 时不画。
    if (margin <= 0 || cardRect.isEmpty() || base.alpha() == 0)
        return;
    // 目标不透明度 A(d)，d = 离卡片边缘的像素数。
    //
    // **曲线必须是高斯的，不能是 (1-d/margin)^2。** 二次曲线在边缘处斜率高、
    // 最外一两像素就掉到 0，实际看到的是"贴边一圈 4~5px 的深色 + 外面什么都没有"，
    // 中间那几像素的差值只有 3~5/255，肉眼分辨不出来——用户反馈"深浅都一样"就是
    // 这个（改半径/改深浅都救不了，改的是这条曲线）。高斯从边缘开始缓慢下降，
    // 过渡铺满整个 margin，才是常见的那种柔和投影。
    //
    // peak 取阴影色自身的 alpha(见 shadowLgColor())；末尾减掉 margin 处的余量，
    // 让 A(margin) 正好归零，否则外面会出现一条边。
    const qreal peak = base.alpha() / 255.0;
    const qreal sigma = qreal(margin) / 2.6;
    const qreal tail = peak * std::exp(-qreal(margin) * margin / (2 * sigma * sigma));
    const auto alphaAt = [peak, sigma, tail, margin](qreal d) {
        if (d >= margin)
            return 0.0;
        return qBound(0.0, peak * std::exp(-d * d / (2 * sigma * sigma)) - tail, 1.0);
    };
    const auto colorAt = [&base, &alphaAt](qreal d) {
        return QColor(base.red(), base.green(), base.blue(), qRound(alphaAt(d) * 255.0));
    };

    // 四条边用线性渐变、四个角用**以卡片角为圆心的径向渐变**。
    //
    // 之前是"叠 margin 个方框"，方框是矩形，角落就是两条边阴影的直角并集，
    // 看上去像两条边的投影硬拼在一起(用户反馈"四个角最不自然")。改成按到
    // 角落的**欧氏距离**算 alpha 之后，角落自然过渡成圆弧，跟边上的曲线是
    // 同一条。渐变的 stop 直接按窗口的逻辑坐标给，DPR 不为 1 时也由 Qt
    // 自己取整，不会出现逐层叠 alpha 那种累计误差。
    const int left = cardRect.left();
    const int top = cardRect.top();
    const int right = cardRect.right() + 1;   // QRect 的 right()/bottom() 是闭区间
    const int bottom = cardRect.bottom() + 1;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(Qt::NoPen);

    const auto makeLinear = [&](const QPointF &inner, const QPointF &outer) {
        QLinearGradient gradient(inner, outer);
        for (int d = 0; d <= margin; ++d)
            gradient.setColorAt(qreal(d) / margin, colorAt(d));
        return gradient;
    };
    const auto makeRadial = [&](const QPointF &center) {
        QRadialGradient gradient(center, margin);
        for (int d = 0; d <= margin; ++d)
            gradient.setColorAt(qreal(d) / margin, colorAt(d));
        return gradient;
    };

    // 边：从卡片边缘(inner)指向最外圈(outer)，只铺卡片那一段长度，角落留给下面。
    painter.fillRect(QRectF(left, top - margin, right - left, margin),
                     makeLinear(QPointF(left, top), QPointF(left, top - margin)));           // 上
    painter.fillRect(QRectF(left, bottom, right - left, margin),
                     makeLinear(QPointF(left, bottom), QPointF(left, bottom + margin)));     // 下
    painter.fillRect(QRectF(left - margin, top, margin, bottom - top),
                     makeLinear(QPointF(left, top), QPointF(left - margin, top)));           // 左
    painter.fillRect(QRectF(right, top, margin, bottom - top),
                     makeLinear(QPointF(right, top), QPointF(right + margin, top)));         // 右

    // 角：圆心就是卡片那个角，半径 margin。方块里超出半径的部分 alpha 为 0。
    painter.fillRect(QRectF(left - margin, top - margin, margin, margin), makeRadial(QPointF(left, top)));
    painter.fillRect(QRectF(right, top - margin, margin, margin), makeRadial(QPointF(right, top)));
    painter.fillRect(QRectF(left - margin, bottom, margin, margin), makeRadial(QPointF(left, bottom)));
    painter.fillRect(QRectF(right, bottom, margin, margin), makeRadial(QPointF(right, bottom)));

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

// QSS 里 "font-size: Npx" 这一类声明是独立于 monoFont()/headingFont() 的
// 第二条字号来源(那两个函数只管 C++ 里显式 setFont() 的地方，QSS 全局
// 规则不会跟着变)——设置页"外观 · 缩放"要对两条路径都生效，这里做一次性
// 正则替换，只动 font-size，不碰 border/min-width 这类(那些大多是 1px
// 发线或者面板尺寸相关，不在这轮缩放范围内)。zoomFactor()==1.0(默认
// 100%)时数值原样不变，不需要额外判断跳过。
// kFontSizeStep(见 theme.h)也在这里加：它是"整体加大一个字号"的档位，
// 与缩放互不干扰——先按缩放比例算，再统一 +1。
QString applyZoomToFontSizes(const QString &qss)
{
    static const QRegularExpression pattern(QStringLiteral("font-size:\\s*(\\d+)px"));
    QString result = qss;
    QRegularExpressionMatchIterator it = pattern.globalMatch(qss);
    // 从后往前替换，避免前面替换导致后面 match 的位置(capturedStart())失效。
    QVector<QRegularExpressionMatch> matches;
    while (it.hasNext())
        matches.append(it.next());
    for (auto matchIt = matches.rbegin(); matchIt != matches.rend(); ++matchIt) {
        const QRegularExpressionMatch &match = *matchIt;
        const int original = match.captured(1).toInt();
        const int scaled = qRound(original * zoomFactor()) + kFontSizeStep;
        result.replace(match.capturedStart(), match.capturedLength(),
                       QStringLiteral("font-size: %1px").arg(scaled));
    }
    return result;
}

// "界面字体"跟"缩放"是同一类问题的另一半：QSS 里硬编码了一批
// font-family: "Barlow"... / "Barlow Condensed", "Barlow"... 声明(标题/
// 正文用的无衬线字体族)，headingFont() 的候选字体列表改了不会波及这些
// 规则。这里只改写以 "Barlow 开头的 font-family 声明——不碰
// "IBM Plex Mono"/monospace 那几条(等宽字体是终端/地址端口这类技术性文本
// 专用的，不受"界面字体"这个设置影响)。
//
// 改写后的族顺序就是**按字符回退的顺序**，这是中西文分开选能成立的前提：
//   [用户选的界面字体] + 原来那几个 Barlow 族 + [用户选的中文字体] + 其余(Noto Sans CJK SC、sans-serif)
// 拉丁字符命中前面的 Barlow Condensed；汉字在 Barlow 里没有字形，往后找到
// 用户选的中文字体。**中文族必须插在 "Noto Sans CJK SC" 前面**——原来全局
// 那条规则里已经写了 Noto，如果把用户的选择追加到末尾，装了 Noto 的机器上
// 汉字永远被 Noto 抢走，设置等于没生效。
//
// 注意这个函数**总是**会改写：中文字体"用户选了"和"内置默认"是两件事，
// 即使两个都没设也还有内置那款要插（内置字体没注册成功时才会原样返回）。
QString applyFontFamilyOverride(const QString &qss)
{
    const QString heading = effectiveHeadingFontFamily();
    // 中文部分：用户选的那款排前面，**内置那款始终接在后面**当兜底（用户选的
    // 字体后来被卸载、或者换机器只带走了配置时，不至于悄悄退到 Noto）。
    const QString chosen = effectiveCjkFontFamily();
    const QString bundled = defaultCjkFontFamily();
    if (heading.isEmpty() && chosen.isEmpty() && bundled.isEmpty())
        return qss;
    static const QRegularExpression pattern(QStringLiteral("font-family:\\s*(\"Barlow[^;]*);"));
    QString result = qss;
    QRegularExpressionMatchIterator it = pattern.globalMatch(qss);
    QVector<QRegularExpressionMatch> matches;
    while (it.hasNext())
        matches.append(it.next());
    for (auto matchIt = matches.rbegin(); matchIt != matches.rend(); ++matchIt) {
        const QRegularExpressionMatch &match = *matchIt;
        // 品牌字标(关于页的 TATOTERM，#AboutName)不改写：跟连接 tab 上的字标一样固定
        // Barlow Condensed(见 theme::brandFont())，不跟界面字体设置/平台默认字体走。
        // 按这条声明所在规则的选择器判断——从匹配处往前找到规则开头的 "{"，再往前到
        // 上一条规则结尾的 "}"，中间那段就是选择器。
        const int braceOpen = qss.lastIndexOf(QLatin1Char('{'), match.capturedStart());
        if (braceOpen >= 0) {
            const int prevClose = qss.lastIndexOf(QLatin1Char('}'), braceOpen);
            const QString selector = qss.mid(prevClose + 1, braceOpen - prevClose - 1);
            if (selector.contains(QStringLiteral("#AboutName")))
                continue;
        }
        QStringList latin;
        QStringList rest;
        for (const QString &raw : match.captured(1).split(QLatin1Char(','))) {
            const QString family = raw.trimmed();
            if (family.isEmpty())
                continue;
            (family.startsWith(QStringLiteral("\"Barlow")) ? latin : rest) << family;
        }
        QStringList families;
        if (!heading.isEmpty())
            families << QStringLiteral("\"%1\"").arg(heading);
        families << latin;
        if (!chosen.isEmpty())
            families << QStringLiteral("\"%1\"").arg(chosen);
        if (!bundled.isEmpty() && bundled != chosen)
            families << QStringLiteral("\"%1\"").arg(bundled);
        families << rest;
        result.replace(match.capturedStart(), match.capturedLength(),
                       QStringLiteral("font-family: %1;").arg(families.join(QStringLiteral(", "))));
    }
    return result;
}

// 设置页"外观 · 文档字体"——知识库里的文档正文共用同一条 font-family 声明
// (assets/qss/tatoterm-light.qss 里 #EditorSource, #EditorPreview, #KbSharedBody
// 那条规则：编辑器两个模式 + 团队共享那一边的只读正文)。跟
// applyFontFamilyOverride() 是同一类改写，但只改**锚定在 #EditorSource 上的
// 那一条**：QSS 里另外十几条 font-family: "IBM Plex Mono" 是标签/说明文字用的，
// 跟文档字体无关，不能碰。
// 另外这一条不需要按字符回退拼中文族——它本来就是等宽族(用户没选时行为跟改动
// 之前源码模式完全一致)，用户在下拉框里选了哪款就用哪款，仍以 monospace 兜底。
//
// 注意顺序：必须排在 applyFontFamilyOverride() 之后——那个函数只认以 "Barlow
// 开头的声明，不会误改这一条；反过来这里也不会碰 Barlow 那批。
QString applyDocumentFontOverride(const QString &qss)
{
    const QString chosen = uiDocumentFontFamilyFlag();
    QStringList families;
    if (!chosen.isEmpty())
        families << QStringLiteral("\"%1\"").arg(chosen);
    families << QStringLiteral("\"IBM Plex Mono\"") << QStringLiteral("monospace");

    // 选择器列表里后面的选择器不写死（以后再加一个共用这条声明的 objectName 时
    // 不用改这个正则）：只锚定开头的 #EditorSource,，中间怎么换行/加选择器都行。
    static const QRegularExpression pattern(
        QStringLiteral("(#EditorSource,\\s*[^{}]*\\{[^{}]*?font-family:\\s*)([^;]+)(;)"));
    QString result = qss;
    const QRegularExpressionMatch match = pattern.match(result);
    if (!match.hasMatch()) {
        // 只在用户真的选了字体时才吭一声：这时静默不改写等于"设置点了没反应"，
        // 大概率是有人改了 QSS 里那个选择器的写法，得回来同步这个正则。
        if (!chosen.isEmpty())
            qWarning() << "[theme] 样式表里找不到文档正文(#EditorSource…)的字体声明，"
                          "文档字体设置没有生效(选择器写法变了？)";
        return result;
    }
    result.replace(match.capturedStart(2), match.capturedLength(2),
                   families.join(QStringLiteral(", ")));
    return result;
}

// Windows：QSS 里二十来处 "IBM Plex Mono", monospace(地址/端口/说明文字这类标签)。
// IBM Plex Mono 没随包分发、Windows 上一般也没装，退到 monospace 之后汉字只能交给
// 系统回退，实测回退到的是宋体(衬线体)，跟界面其它地方的微软雅黑放在一起很突兀。
// 在 monospace 前面接上 Consolas(Windows 自带等宽)和当前中文字体。Linux 上
// fontconfig 的 monospace 一般解析到 Noto 系列、汉字本来就是无衬线，不改。
// 排在 applyDocumentFontOverride() 之后：那条改写过的文档字体声明如果仍以
// "IBM Plex Mono", monospace 结尾，也一并补上，效果一样。
QString applyMonoFallbackOverride(const QString &qss)
{
    // 等宽那条链里只有拉丁字体，汉字按平台各自回退（Windows 落到雅黑、Linux 落到
    // Noto）。现在等宽字体随包分发、三平台字形一致了，这里把内置中文接在它后面，
    // 让这几处的汉字也跟着统一；三平台都做，不再只改 Windows。
    QString cjk = effectiveCjkFontFamily();
    if (cjk.isEmpty())
        cjk = defaultCjkFontFamily();
    QString replacement = QStringLiteral("\"IBM Plex Mono\", ");
    if (!cjk.isEmpty())
        replacement += QStringLiteral("\"%1\", ").arg(cjk);
    replacement += QStringLiteral("monospace");
    static const QRegularExpression pattern(QStringLiteral("\"IBM Plex Mono\",\\s*monospace"));
    QString result = qss;
    result.replace(pattern, replacement);
    return result;
}
} // namespace

#ifdef Q_OS_WIN
namespace {
// QSS 里凡是声明了 font-size/font-family 的控件，Qt 会**重新生成**一份 QFont，
// 这份字体不继承 main.cpp 设在应用字体上的 PreferNoHinting / NoSubpixelAntialias。
// 结果就是：同一个界面里，代码 setFont() 的地方是灰度抗锯齿，QSS 控件的文字却按
// 像素网格 + ClearType 渲染，笔画边缘是硬台阶（列表正文、设置页左侧导航都踩过）。
// 这里在控件 polish 之后把这两个设置补回去。
void applyFontRendering(QWidget *widget)
{
    if (widget == nullptr)
        return;
    QFont f = widget->font();
    if (f.hintingPreference() == QFont::PreferNoHinting
        && (f.styleStrategy() & QFont::NoSubpixelAntialias)) {
        return;
    }
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::StyleStrategy(f.styleStrategy() | QFont::NoSubpixelAntialias));
    widget->setFont(f);
}

class FontRenderingFilter : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        // Polish 发生在 QSS 应用之后；再排到下一轮事件循环，保证不被这次 polish
        // 里刚生成的字体覆盖回去。
        if (event->type() == QEvent::Polish) {
            if (auto *widget = qobject_cast<QWidget *>(watched)) {
                QTimer::singleShot(0, widget, [widget]() { applyFontRendering(widget); });
            }
        }
        return false;
    }
};
} // namespace
#endif

void installFontRenderingFix(QApplication &app)
{
#ifdef Q_OS_WIN
    static bool installed = false;
    if (installed)
        return;
    installed = true;
    app.installEventFilter(new FontRenderingFilter(&app));
#else
    Q_UNUSED(app);
#endif
}

void applyStyleSheet(QApplication &app)
{
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(app);
    // 用 darkModeFlag()(已经是"覆盖优先，否则系统值"的有效结果，见
    // watchColorScheme()/effectiveDark())而不是直接问 watcher.isDark()——
    // watcher 只知道真实系统深浅色，不知道用户在设置页选的覆盖；main.cpp
    // 保证 watchColorScheme() 先于这个函数调用，所以第一次 rebuild() 时
    // darkModeFlag() 已经是正确的初始有效值。之后每次 darkChanged 信号
    // (不管是系统真的变了、还是 setColorSchemeOverride() 手动重放的同一个
    // 信号)触发时，watchColorScheme() 连的那个 slot 在连接顺序上排在这个
    // slot 前面(main.cpp 里 watchColorScheme() 先调用)，会先把 darkModeFlag()
    // 更新成新的有效值，这里读到的就是新值。
    const auto rebuild = [&app]() {
        QString qss = readResourceFile(QStringLiteral(":/qss/tatoterm-light.qss"));
        if (highContrast())
            qss += readResourceFile(QStringLiteral(":/qss/tatoterm-highcontrast.qss"));
        else if (darkModeFlag())
            qss += readResourceFile(QStringLiteral(":/qss/tatoterm-dark.qss"));
        app.setStyleSheet(
            applyMonoFallbackOverride(applyDocumentFontOverride(applyFontFamilyOverride(applyZoomToFontSizes(qss)))));
#ifdef Q_OS_WIN
        // setStyleSheet() 会让所有控件重新 polish，字体也跟着重生成；这里立刻修一遍。
        for (QWidget *widget : QApplication::allWidgets())
            applyFontRendering(widget);
#endif
    };
    rebuild();
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, &app, [rebuild](bool) { rebuild(); });
}

void watchColorScheme(QApplication &app)
{
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(app);
    darkModeFlag() = effectiveDark(watcher.isDark());
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, &app, [](bool systemDark) {
        darkModeFlag() = effectiveDark(systemDark);
        // 自绘控件(TabItem/HoverRowDelegate/FilterRow 等)在 paintEvent 里
        // 直接调 bg()/text() 之类的函数，它们自己不知道这几个函数的返回值
        // 变了——挨个 update() 一遍逼它们用新颜色重画，笨但可靠，桌面应用
        // 这点 widget 数量谈不上性能问题。
        const auto widgets = QApplication::allWidgets();
        for (QWidget *w : widgets)
            w->update();
    });
}

void setColorSchemeOverride(const QString &mode)
{
    const QString normalized = (mode == QStringLiteral("light") || mode == QStringLiteral("dark")
                               || mode == QStringLiteral("high-contrast"))
        ? mode
        : QStringLiteral("system");
    QSettings settings;
    settings.setValue(QStringLiteral("appearance/colorScheme"), normalized);
    colorSchemeOverrideFlag() = normalized;

    // 复用 ColorSchemeWatcher::darkChanged 这同一条广播路径——不新写一套
    // "重新拼样式表 + 重刷调色板 + update() 全部 widget"的逻辑。watchColorScheme()/
    // applyBasePalette()/applyStyleSheet() 三个函数已经把各自的 rebuild 逻辑连在
    // 这个信号上了(main.cpp 里三个都调用过)，这里直接拿共享的 watcher 手动把信号
    // 重放一遍，用真实系统值当参数——参数本身在 watchColorScheme() 的槽里会被
    // effectiveDark() 重新按新的覆盖值计算一遍，不会被系统值污染。darkChanged
    // 是 public 信号(class 定义里在 "public:" 之后没有另起 access specifier)，
    // 外部可以直接调用触发。
    if (qApp == nullptr)
        return;
    auto *application = qobject_cast<QApplication *>(qApp);
    if (application == nullptr)
        return;
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(*application);
    emit watcher.darkChanged(watcher.isDark());
}

QString colorSchemeOverride()
{
    return colorSchemeOverrideFlag();
}

void setZoomPercent(int percent)
{
    const int normalized = (percent == 90 || percent == 100 || percent == 110 || percent == 125) ? percent : 100;
    QSettings().setValue(QStringLiteral("appearance/zoom"), normalized);
    zoomPercentFlag() = normalized;
}

int zoomPercent()
{
    return zoomPercentFlag();
}

void setUiHeadingFontFamily(const QString &family)
{
    const QString normalized = canonicalFontFamily(family.trimmed());
    QSettings().setValue(QStringLiteral("appearance/headingFontFamily"), normalized);
    uiHeadingFontFamilyFlag() = normalized;
}

QString uiHeadingFontFamily()
{
    return uiHeadingFontFamilyFlag();
}

void setUiCjkFontFamily(const QString &family)
{
    const QString normalized = canonicalFontFamily(family.trimmed());
    QSettings().setValue(QStringLiteral("appearance/cjkFontFamily"), normalized);
    uiCjkFontFamilyFlag() = normalized;
}

QString uiCjkFontFamily()
{
    return uiCjkFontFamilyFlag();
}

void setUiDocumentFontFamily(const QString &family)
{
    const QString normalized = family.trimmed();
    QSettings().setValue(QStringLiteral("appearance/documentFontFamily"), normalized);
    uiDocumentFontFamilyFlag() = normalized;
}

QString uiDocumentFontFamily()
{
    return uiDocumentFontFamilyFlag();
}

QString defaultDocumentFontFamily()
{
    // QSS 里那条候选族的首选是 "IBM Plex Mono"(设计稿走 Google Fonts CDN 引入
    // 的，没随包分发)，本机没装的话 Qt 会回退到系统等宽字体——QFontInfo 问出
    // 的就是真正命中的那一款，设置页下拉框显示它才不会指着一个不存在的族名。
    return QFontInfo(QFont(QStringLiteral("IBM Plex Mono"))).family();
}

void styleDynamic(QWidget *widget, std::function<void()> apply)
{
    apply();
    ColorSchemeWatcher &watcher = sharedColorSchemeWatcher(*qApp);
    QObject::connect(&watcher, &ColorSchemeWatcher::darkChanged, widget, [apply](bool) { apply(); });
}

} // namespace theme
