// 内置中文字体（未来荧黑 / Glow Sans SC 压缩体）的检查。
//
// 背景：发行版基本都不会预装这款字体，而它决定了**整个界面的汉字观感**（中文在
// QSS 里是当回退族用的）。所以它随包分发（assets/fonts/GlowSansSC-Compressed-
// Regular.otf → :/fonts/...，见 assets/fonts/README.md），用户没在"设置 · 外观 ·
// 中文字体"里选的时候就用它。
//
// 但**光注册还不够**：这款字体是压缩字形（OS/2 usWidthClass = 2 = 62.5%），
// 当回退字体用时 Qt 会按「请求宽度 100% ÷ 字体自报 62.5%」做合成横向拉伸，汉字
// 被撑宽约 1.6 倍（字形轮廓没换，只是 X 方向拉宽）——看起来"不是那款瘦字体"。
// 这个坑以前只在用户自己装了压缩中文字体时才撞到（见 style/cjkfontnormalizer.cpp
// 顶部的完整记录），现在它成了默认字体，所以必须**默认就消掉**，否则所有人的
// 汉字都是拉宽的。
//
// 这个测试就钉这几件事：字体真的编进了 qrc、默认族名解析得到、默认回退链里汉字
// 走的是它、以及**规范化前后宽度真的从 1.6 倍变回 1.0 倍**（先测"坏"的那一边，
// 再调规范化解掉，两边都断言，免得规范化哪天悄悄不生效还看不出来）。
//
// 跑法（两种模式，必须在**两个进程**里跑：theme.cpp 里那几个值是函数内 static，
// 第一次读就缓存住了，同一个进程里改不了）：
//   tools/build_against_app.sh tools/unit-tests/bundled_font.cpp /tmp/bundled_font
//   QT_QPA_PLATFORM=offscreen /tmp/bundled_font            # 默认（什么都没设）
//   QT_QPA_PLATFORM=offscreen /tmp/bundled_font gone       # 选过一款现在没了的字体
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QLabel>
#include <QSettings>
#include <QWidget>
#include <cstdio>

#include "style/cjkfontnormalizer.h"
#include "style/theme.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

// 量一段汉字的宽度。用 boundingRect().width()：它就是布局分到的横向空间，
// 拉伸/不拉伸的差别在这里是 1.6 倍，非常明显。
static int cjkWidth(const QFont &font)
{
    QFont f = font;
    f.setPointSize(16);
    return QFontMetrics(f).boundingRect(QStringLiteral("汉字宽")).width();
}

// 按**和 like 一样的字号**构造一个单族字体，用来当"如果真是这款字体渲染的，
// 应该是多宽"的参照。字号必须照着来：QSS 里写的是 14px，控件字体是像素大小，
// 而硬写 setPixelSize(14) 量出来会差两像素（踩过：36 vs 34，看起来像"字体不对"，
// 其实只是字号没对齐）。
static QFont fontAtSameSize(const QString &family, const QFont &like)
{
    QFont f(family);
    if (like.pixelSize() > 0)
        f.setPixelSize(like.pixelSize());
    else
        f.setPointSizeF(like.pointSizeF());
    return f;
}

int main(int argc, char **argv)
{
    // 必须排在所有 QSettings 读取之前（theme.cpp 里那些是函数内 static，第一次
    // 读就缓存住了）。指向一个空目录 = 相当于"全新安装、什么都没设过"，这样
    // 测的就是**默认行为**，不受开发机上 [appearance] cjkFontFamily 的影响。
    const QString sandbox = QStringLiteral("/tmp/tatoterm-bundled-font-test");
    QDir(sandbox).removeRecursively();
    QDir().mkpath(sandbox);
    qputenv("XDG_CONFIG_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_DATA_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_CACHE_HOME", sandbox.toLocal8Bit());

    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    // 跟应用里一样，否则 QSettings 会落到"Unknown Organization"那份文件上，
    // "用户选过什么"这个前提就模拟不出来了。
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));

    // 模式：默认（什么都没设过）/ gone（选过一款中文字体，那款现在本机没有了）。
    const QString mode = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("default");
    const QString goneFamily = QStringLiteral("TatoTerm 测试用不存在的字体");
    if (mode == QStringLiteral("gone")) {
        QSettings settings;
        settings.setValue(QStringLiteral("appearance/cjkFontFamily"), goneFamily);
        settings.sync();
        printf("[信息] 模式 gone：假装用户选过「%s」，而这款字体现已不存在\n",
               qPrintable(goneFamily));
    } else {
        printf("[信息] 模式 default：什么设置都没写过（相当于全新安装）\n");
    }

    // ── 1) 字体真的编进程序了 ──
    // 这是"程序自带字体"这句话本身：不是靠系统装，是从 qrc 里读出来的字节。
    const QString resource = QString::fromLatin1(theme::kCjkFontResource);
    QFile fontFile(resource);
    const bool exists = fontFile.exists();
    check(exists, QStringLiteral("内置中文字体在 qrc 里"),
          QStringLiteral("%1，%2 字节").arg(resource).arg(fontFile.size()));
    if (!exists) {
        printf("\n有失败项：%d 项失败\n", g_failures + 1);
        return 1;
    }

    // 先只注册内置字体（不注册 Barlow：这个测试只关心中文那一段，少一个变量）。
    theme::registerBundledFonts();
    const QString bundled = theme::defaultCjkFontFamily();
    check(!bundled.isEmpty(), QStringLiteral("内置中文字体注册成功且拿到了族名"),
          QStringLiteral("族名「%1」").arg(bundled));
    check(QFontDatabase::families().contains(bundled),
          QStringLiteral("这个族名在 QFontDatabase 里查得到"));
    if (bundled.isEmpty()) {
        printf("\n有失败项：%d 项失败\n", g_failures + 1);
        return 1;
    }

    // ── 2) 默认回退链（拉丁走 Barlow、汉字走内置中文字体）──
    QFont chain(QStringList{QStringLiteral("Barlow Condensed"), bundled});
    QFont solo(QStringList{bundled});
    const int chainBefore = cjkWidth(chain);
    const int soloWidth = cjkWidth(solo);
    const double ratioBefore = soloWidth > 0 ? double(chainBefore) / soloWidth : 0.0;

    // 规范化之前**应该**是拉伸的（1.5~1.7 倍）。这一条不是在夸现状，而是确认
    // "这个测试量得出拉伸"——量不出来的话下面那条"规范化后不拉伸"就没有意义。
    check(ratioBefore > 1.3 && ratioBefore < 1.9,
          QStringLiteral("规范化前确实是拉伸的（这条用来证明测试量得出来）"),
          QStringLiteral("单族 %1px，回退链 %2px，%3 倍")
              .arg(soloWidth)
              .arg(chainBefore)
              .arg(ratioBefore, 0, 'f', 3));

    // ── 3) 规范化之后不能再有拉伸 ──
    theme::normalizeCjkFontWidth();
    const int chainAfter = cjkWidth(chain);
    const double ratioAfter = soloWidth > 0 ? double(chainAfter) / soloWidth : 0.0;
    check(ratioAfter > 0.97 && ratioAfter < 1.03,
          QStringLiteral("规范化后回退链与单族宽度一致（汉字没有被横向拉伸）"),
          QStringLiteral("单族 %1px，回退链 %2px，%3 倍")
              .arg(soloWidth)
              .arg(chainAfter)
              .arg(ratioAfter, 0, 'f', 3));

    // ── 4) 默认样式表里，"默认中文字体"排在 Noto 前面 ──
    // 插到 Noto **后面**就白搭：那台机器上只要装了 Noto，汉字永远被 Noto 抢走，
    // 内置字体等于没生效（applyFontFamilyOverride() 里那段注释写的就是这个）。
    //
    // 只在**那一条 font-family 声明内部**比顺序，不要在整份 QSS 里 indexOf：
    // 第一版就是这么写的，结果命中了 QSS 注释里提到的 "Noto Sans CJK SC"
    // （注释排在规则前面），报出"内置字体在后面"的假失败。取第一条以
    // "Barlow Condensed" 开头的声明，截到分号为止。
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);
    const QString qss = app.styleSheet();
    const int declStart = qss.indexOf(QStringLiteral("font-family: \"Barlow Condensed\""));
    const int declEnd = declStart < 0 ? -1 : qss.indexOf(QLatin1Char(';'), declStart);
    const QString declaration =
        declStart < 0 || declEnd < 0 ? QString() : qss.mid(declStart, declEnd - declStart);
    const int bundledAt = declaration.indexOf(QStringLiteral("\"%1\"").arg(bundled));
    const int notoAt = declaration.indexOf(QStringLiteral("\"Noto Sans CJK SC\""));
    check(bundledAt >= 0, QStringLiteral("默认样式表的字体声明里带上了内置中文字体"),
          declaration);

    if (mode == QStringLiteral("gone")) {
        // 用户选的那款字体不在了：链里应该还有它一份(无效族名，Qt 会跳过)，
        // 但**内置那款必须接在后面**，否则汉字就悄没声地退到 Noto 了——那样
        // "程序自带字体"在有旧配置的机器上等于没有。
        const int goneAt = declaration.indexOf(QStringLiteral("\"%1\"").arg(goneFamily));
        check(goneAt >= 0 && bundledAt > goneAt,
              QStringLiteral("失效的用户选择后面接着内置中文字体"),
              QStringLiteral("位置：用户 %1，内置 %2").arg(goneAt).arg(bundledAt));
        check(bundledAt >= 0 && notoAt >= 0 && bundledAt < notoAt,
              QStringLiteral("内置中文字体仍然排在 \"Noto Sans CJK SC\" 前面"),
              QStringLiteral("位置 %1 vs %2").arg(bundledAt).arg(notoAt));

        // 落到真控件上：这时汉字应该仍然由内置那款渲染（宽度等于单族），
        // 而不是落到 Noto。Noto 的宽度一并打出来当对照。
        QWidget host;
        auto *label = new QLabel(QStringLiteral("汉字宽"), &host);
        host.show();
        QCoreApplication::processEvents();
        const QFont labelFont = label->font();
        const int viaWidget = QFontMetrics(labelFont).horizontalAdvance(QStringLiteral("汉字宽"));
        const int viaBundled =
            QFontMetrics(fontAtSameSize(bundled, labelFont)).horizontalAdvance(QStringLiteral("汉字宽"));
        const int viaNoto = QFontMetrics(fontAtSameSize(QStringLiteral("Noto Sans CJK SC"), labelFont))
                                .horizontalAdvance(QStringLiteral("汉字宽"));
        check(viaWidget == viaBundled,
              QStringLiteral("失效选择下汉字仍走内置字体（没退到 Noto）"),
              QStringLiteral("控件 %1px，内置 %2px，Noto %3px").arg(viaWidget).arg(viaBundled).arg(viaNoto));

        printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
        return g_failures == 0 ? 0 : 1;
    }

    check(bundledAt >= 0 && notoAt >= 0 && bundledAt < notoAt,
          QStringLiteral("同一份声明里它排在 \"Noto Sans CJK SC\" 前面"),
          QStringLiteral("位置 %1 vs %2").arg(bundledAt).arg(notoAt));

    // ── 5) headingFont() 的族列表里也有它（自绘文字走这条，不经过 QSS）──
    const QStringList headingFamilies = theme::headingFont(14).families();
    check(headingFamilies.contains(bundled), QStringLiteral("headingFont() 的候选族里有它"),
          headingFamilies.join(QStringLiteral(", ")));
    // 而且是**排在拉丁族后面**：反过来的话整段文字（包括拉丁字符）都会用中文
    // 字体里的拉丁字形，Barlow Condensed 的窄字宽就没了。
    const int bundledIndex = headingFamilies.indexOf(bundled);
    const int barlowIndex = headingFamilies.indexOf(QStringLiteral("Barlow Condensed"));
    check(barlowIndex >= 0 && barlowIndex < bundledIndex,
          QStringLiteral("它排在 Barlow Condensed 后面（拉丁字符走 Barlow）"));

    // ── 6) 真实控件上：QSS 解析出来的字体链里确实有它，且汉字真的没被拉伸 ──
    // 前面几条查的是"配置对不对"，这一条查"落到控件上是什么样"：拿一个真
    // QLabel（被 QWidget 那条全局规则覆盖）问它的 font()。
    QWidget host;
    auto *label = new QLabel(QStringLiteral("汉字宽"), &host);
    host.show();
    QCoreApplication::processEvents();
    const QFont labelFont = label->font();
    check(labelFont.families().contains(bundled),
          QStringLiteral("界面控件的字体链里有内置中文字体"),
          labelFont.families().join(QStringLiteral(", ")));

    QFont reference = fontAtSameSize(bundled, labelFont);
    const int viaWidget = QFontMetrics(labelFont).horizontalAdvance(QStringLiteral("汉字宽"));
    const int viaBundled = QFontMetrics(reference).horizontalAdvance(QStringLiteral("汉字宽"));
    const double ratio = viaBundled > 0 ? double(viaWidget) / viaBundled : 0.0;
    check(ratio > 0.97 && ratio < 1.03,
          QStringLiteral("界面上的汉字宽度与内置字体单族一致（既是它、也没被拉伸）"),
          QStringLiteral("控件 %1px，内置单族 %2px，%3 倍")
              .arg(viaWidget)
              .arg(viaBundled)
              .arg(ratio, 0, 'f', 3));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
