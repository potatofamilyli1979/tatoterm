// 图标栏（左侧那一条）的图标：连接 / 知识库 / 团队 / 消息 / 升级 / 账号 / 设置——
// 现在整条都是线框 SVG。
//
// 这几个位置原来用的是 Unicode 字形（⌂ ▤ ☺），两个问题：
//   ① 语义不直观——⌂ 更像"主页"、☺ 完全看不出是团队；
//   ② 大小参差、而且跟着"外观 · 界面字体"变——这一栏现在是字形当图标，
//      全局 QSS 的 font-family 一改（那一项会改写它），同一组图标在不同
//      设置下长得不一样。
//
// 先量过一轮字形方案（数据留在这里，省得以后又走一遍）：
//   字形     字体链=Symbola 优先            字体链=Noto Color Emoji 优先
//   ⌂ U+2302 11x14 单色                     11x14 单色
//   ▤ U+25A4 14x14 单色                     14x14 单色
//   ☺ U+263A 18x18 单色（这条链下）         19x18 彩色
//   🔗 U+1F517 19x20 彩色（Symbola 没有这个码位，回退到 emoji）
//   🎓 U+1F393 19x17 彩色
//   👥 U+1F465 19x16 彩色
//   结论：想要的三个字形在本机只有**彩色 emoji**版本，压在选中态的蓝底
//   (#5980a6) 上对比度很差（实测链环几乎看不见），而且彩色块跟这一栏的单色
//   线框图标完全不搭。所以改成线框 SVG（assets/icons/ui/{link,graduation-cap,
//   users}.svg），它们跟已有的 chevron/close/check 是同一套画法。
//
// 这个测试断言三件事（都是真 ConnectionManagerView，不是复刻控件）：
//   ① 三个位置的图标真的加载出来了（资源没进 qrc 时 QIcon 是 null，界面上
//      就是一块空白——chevron-down.svg 当年就是这么空的）；
//   ② iconSize 是 QSS 给的那一档（20px，与旁边 21px 字号的字形图标视觉相当）；
//   ③ 颜色按状态填：选中=压在蓝底上的浅色，未选中=主题文字色 60%——
//      SVG 在这套做法里只当**蒙版**用，颜色是代码 SourceIn 填的。
//
// 跑法（DPR 也要换着跑，图标是逐档生成的位图）：
//   tools/build_against_app.sh tools/unit-tests/rail_icons.cpp /tmp/rail_icons
//   QT_QPA_PLATFORM=offscreen XDG_DATA_HOME=/tmp/rail_icons-data /tmp/rail_icons
//   QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=2 XDG_DATA_HOME=/tmp/rail_icons-data /tmp/rail_icons
#include <QApplication>
#include <QImage>
#include <QToolButton>
#include <QWidget>
#include <cstdio>

#include "connectionmanager/connectionmanagerview.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/cjkfontnormalizer.h"
#include "style/theme.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    if (!ok)
        ++g_failures;
    std::printf("[%s] %s\n", ok ? "通过" : "失败", qUtf8Printable(what));
}

// 图标的"颜色"：取非透明像素的平均色。蒙版着色是 SourceIn 整体填充，
// 所以所有非透明像素应当是同一个颜色（抗锯齿边缘会有 alpha 差异，但色相一致）。
static QColor averageInkColor(const QPixmap &pixmap, const char *debugLabel = nullptr)
{
    const QImage img = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
    qint64 r = 0, g = 0, b = 0;
    int n = 0;
    int opaque = 0, translucent = 0, transparent = 0;
    QColor firstOpaque, firstTranslucent;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.alpha() < 40) {
                ++transparent;
                continue;
            }
            if (c.alpha() >= 200) {
                ++opaque;
                if (!firstOpaque.isValid())
                    firstOpaque = c;
            } else {
                ++translucent;
                if (!firstTranslucent.isValid())
                    firstTranslucent = c;
            }
            r += c.red();
            g += c.green();
            b += c.blue();
            ++n;
        }
    }
    if (debugLabel != nullptr) {
        std::printf("    [诊断 %s] 图 %dx%d dpr=%.2f 透明=%d 半透明=%d 不透明=%d"
                    "  首个半透明=#%02x%02x%02x a=%d  首个不透明=#%02x%02x%02x a=%d\n",
                    debugLabel, img.width(), img.height(), pixmap.devicePixelRatio(), transparent,
                    translucent, opaque, firstTranslucent.red(), firstTranslucent.green(),
                    firstTranslucent.blue(), firstTranslucent.alpha(), firstOpaque.red(),
                    firstOpaque.green(), firstOpaque.blue(), firstOpaque.alpha());
    }
    if (n == 0)
        return QColor();
    return QColor(int(r / n), int(g / n), int(b / n));
}

static bool nearColor(const QColor &actual, const QColor &expected, int tol = 12)
{
    return actual.isValid() && std::abs(actual.red() - expected.red()) <= tol
           && std::abs(actual.green() - expected.green()) <= tol
           && std::abs(actual.blue() - expected.blue()) <= tol;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    theme::registerBundledFonts();
    theme::normalizeCjkFontWidth();
    theme::watchColorScheme(app);
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);

    ProfileStore store;
    store.open();
    CredentialStore credentials;
    TrustStore trust;
    trust.open();
    SyncClient sync(&store, &credentials);
    KbDocumentStore kb;
    kb.open();

    ConnectionManagerView view(&store, &credentials, &sync, &kb, &trust);
    view.resize(960, 620);
    view.show();
    QApplication::processEvents();

    auto *rail = view.findChild<QWidget *>(QStringLiteral("IconRail"));
    check(rail != nullptr, QStringLiteral("找得到图标栏（#IconRail）"));
    if (rail == nullptr)
        return 1;

    const QColor idle = theme::textAlpha(60);      // 未选中：主题文字色 60%
    const QColor active(0xf2, 0xf2, 0xf3);         // 选中：压在 #5980a6 上的浅色

    const struct
    {
        const char *tooltip;
        const char *svg;
        bool checkable; // 上半部分三个是互斥的主视图（会进 checked 态），下半部分是弹窗入口
    } kExpected[] = {
        {"连接", ":/icons/link.svg", true},
        {"知识库", ":/icons/graduation-cap.svg", true},
        {"团队", ":/icons/users.svg", true},
        {"消息", ":/icons/message.svg", false},
        {"升级", ":/icons/upgrade.svg", false},
        {"账号与同步(未登录)", ":/icons/account.svg", false},
        {"设置", ":/icons/settings.svg", false},
    };

    for (const auto &expected : kExpected) {
        QToolButton *button = nullptr;
        for (QToolButton *candidate : rail->findChildren<QToolButton *>()) {
            if (candidate->toolTip() == QString::fromUtf8(expected.tooltip)) {
                button = candidate;
                break;
            }
        }
        const QString label = QString::fromUtf8(expected.tooltip);
        check(button != nullptr, QStringLiteral("图标栏上有「%1」按钮").arg(label));
        if (button == nullptr)
            continue;

        check(!button->icon().isNull(), QStringLiteral("「%1」的图标加载出来了（不是空白）").arg(label));
        check(button->iconSize() == QSize(20, 20),
              QStringLiteral("「%1」的 iconSize 是 QSS 给的 20x20（实际 %2x%3）")
                  .arg(label)
                  .arg(button->iconSize().width())
                  .arg(button->iconSize().height()));

        // 颜色按状态：主视图里当前那个是 checked，其它（含下半部分的弹窗入口）都是未选中
        const QColor want = button->isChecked() ? active : idle;
        const QColor got = averageInkColor(button->icon().pixmap(QSize(20, 20), 1), expected.tooltip);
        check(nearColor(got, want),
              QStringLiteral("「%1」图标颜色跟状态一致（期望 #%2%3%4，实际 #%5%6%7）")
                  .arg(label)
                  .arg(want.red(), 2, 16, QLatin1Char('0'))
                  .arg(want.green(), 2, 16, QLatin1Char('0'))
                  .arg(want.blue(), 2, 16, QLatin1Char('0'))
                  .arg(got.red(), 2, 16, QLatin1Char('0'))
                  .arg(got.green(), 2, 16, QLatin1Char('0'))
                  .arg(got.blue(), 2, 16, QLatin1Char('0')));

        if (!expected.checkable)
            continue;

        // 切一下选中态：颜色要跟着变（buttonToggled -> refreshRailIcons()）
        button->setChecked(!button->isChecked());
        QApplication::processEvents();
        const QColor after = averageInkColor(button->icon().pixmap(QSize(20, 20), 1));
        const QColor wantAfter = button->isChecked() ? active : idle;
        check(nearColor(after, wantAfter),
              QStringLiteral("「%1」切换选中态后图标重新着色了").arg(label));
        button->setChecked(!button->isChecked()); // 复原
        QApplication::processEvents();
    }

    std::printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
