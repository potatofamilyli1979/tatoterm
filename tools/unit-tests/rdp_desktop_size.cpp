// RDP 桌面尺寸决策的单元测试（纯函数，不需要服务端、不需要真连一台机器）。
//
// 为什么值得单独测：这一项决定的正是"远程桌面的文字看起来多大"，而且
// "要不要乘 devicePixelRatio"这一步很容易搞反——搞反了不会报错、也不会崩，
// 只会在 HiDPI 笔记本上让远程文字只有一半大（用户实测反馈过的那个现象：
// Win7 + 200% 缩放，分辨率过高、字看不清）。纯函数就是为这个抽出来的。
//
// 编译：tools/build_against_app.sh tools/unit-tests/rdp_desktop_size.cpp /tmp/rdp_desktop_size
#include <QCoreApplication>
#include <QSize>
#include <cstdio>

#include "rdp/rdpdesktopsize.h"

static int g_failures = 0;

static void checkDynamic(const rdpdesktopsize::DynamicRequest &actual, bool valid, const QSize &size,
                        int scale, bool reconnect, const QString &what)
{
    const bool ok = actual.valid == valid && actual.size == size && actual.scaleFactor == scale
                    && actual.needsReconnect == reconnect;
    printf("%s %s（期望 valid=%d %dx%d scale=%d reconnect=%d，实际 valid=%d %dx%d scale=%d reconnect=%d）\n",
           ok ? "[通过]" : "[失败]", qPrintable(what), valid, size.width(), size.height(), scale,
           reconnect, actual.valid, actual.size.width(), actual.size.height(), actual.scaleFactor,
           actual.needsReconnect);
    if (!ok)
        ++g_failures;
}

static void checkSize(const QSize &actual, const QSize &expected, const QString &what)
{
    const bool ok = actual == expected;
    printf("%s %s（期望 %dx%d，实际 %dx%d）\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           expected.width(), expected.height(), actual.width(), actual.height());
    if (!ok)
        ++g_failures;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);

    const QSize screen(1280, 800);

    // 1) 1 倍缩放的普通屏：跟随本机 == 物理分辨率 == 屏幕尺寸，1:1 清晰。
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("logical"), screen, 1.0), QSize(1280, 800),
              QStringLiteral("1x 屏 · 跟随本机"));
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("physical"), screen, 1.0), QSize(1280, 800),
              QStringLiteral("1x 屏 · 物理分辨率"));

    // 2) 2 倍缩放的屏：**这是这一项存在的理由**——跟随本机请求 1280x800（远端
    //    的字按这个尺寸渲染），本机再放大到 2560x1600，文字看起来才是正常大小。
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("logical"), screen, 2.0), QSize(1280, 800),
              QStringLiteral("2x 屏 · 跟随本机（不乘缩放比，文字大小正确）"));
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("physical"), screen, 2.0), QSize(2560, 1600),
              QStringLiteral("2x 屏 · 物理分辨率（乘缩放比，1:1 但文字偏小）"));

    // 3) 1.5 倍缩放（Wayland 上常见）：必须四舍五入，截断会因为浮点误差少一像素。
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("physical"), screen, 1.5), QSize(1920, 1200),
              QStringLiteral("1.5x 屏 · 物理分辨率（1.5 倍要四舍五入）"));

    // 4) 固定尺寸：跟屏幕无关，就是它自己；设置页下拉框里的三个选项都要能认。
    for (const QString &option : rdpdesktopsize::fixedSizeOptions()) {
        const QStringList parts = option.split(QLatin1Char('x'));
        checkSize(rdpdesktopsize::requestedSize(option, screen, 2.0),
                  QSize(parts.at(0).toInt(), parts.at(1).toInt()),
                  QStringLiteral("固定尺寸 %1（2x 屏上也原样请求）").arg(option));
    }

    // 5) 坏值兜底：不能把 0 或者 10 万这种尺寸发给服务端（握手会失败/服务端拒绝）。
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("0x0"), screen, 1.0), QSize(1280, 800),
              QStringLiteral("固定尺寸 0x0 → 兜底到 1280x800"));
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("99999x99999"), screen, 1.0),
              QSize(1280, 800), QStringLiteral("固定尺寸超大 → 兜底到 1280x800"));
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("1280x"), screen, 1.0), QSize(1280, 800),
              QStringLiteral("固定尺寸缺高度 → 兜底到 1280x800"));

    // 6) 拿不到屏幕（screenLogical 无效）时不崩、不返回 0 尺寸。
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("logical"), QSize(), 2.0), QSize(1280, 800),
              QStringLiteral("拿不到屏幕 · 跟随本机 → 1280x800"));

    // 7) 设置值不认识（手改过 QSettings、或者以后删了某个模式）：退回"文字大小
    //    正确"那一档，而不是物理分辨率——默认值的选择上，可读性优先于清晰度。
    checkSize(rdpdesktopsize::requestedSize(QStringLiteral("banana"), screen, 2.0), QSize(1280, 800),
              QStringLiteral("取值不认识 → 按跟随本机处理"));

    // 8) 窗口缩放/全屏时跟随窗口（dynamicRequest）。
    //    Win8.1+（有 Display Control）：logical 模式发物理像素 + DPI 缩放，
    //    physical 模式发物理像素 + 100%。
    const QSize view(1280, 800);
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("logical"), view, 2.0, true),
                 true, QSize(2560, 1600), 200, false,
                 QStringLiteral("2x · 跟随本机 · 支持动态分辨率 → 物理像素 + 200%"));
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("physical"), view, 2.0, true),
                 true, QSize(2560, 1600), 100, false,
                 QStringLiteral("2x · 物理分辨率 · 支持动态分辨率 → 物理像素 + 100%"));
    //    Win7（无 Display Control）：logical 模式发逻辑像素，physical 模式发物理
    //    像素，两种都必须重连才能生效。
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("logical"), view, 2.0, false),
                 true, QSize(1280, 800), 100, true,
                 QStringLiteral("2x · 跟随本机 · Win7 → 逻辑像素 + 需要重连"));
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("physical"), view, 2.0, false),
                 true, QSize(2560, 1600), 100, true,
                 QStringLiteral("2x · 物理分辨率 · Win7 → 物理像素 + 需要重连"));
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("logical"), view, 1.0, false),
                 true, QSize(1280, 800), 100, true,
                 QStringLiteral("1x · 跟随本机 · Win7 → 窗口像素"));
    //    固定尺寸 / 窗口尺寸无效：不跟随窗口（valid=false）。
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("1280x800"), view, 2.0, true),
                 false, QSize(), 100, false, QStringLiteral("固定尺寸 → 不跟随窗口"));
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("logical"), QSize(), 2.0, true),
                 false, QSize(), 100, false, QStringLiteral("窗口尺寸无效 → 不请求"));
    //    取值不认识按 logical 处理（与 requestedSize() 一致）。
    checkDynamic(rdpdesktopsize::dynamicRequest(QStringLiteral("banana"), view, 2.0, true),
                 true, QSize(2560, 1600), 200, false,
                 QStringLiteral("取值不认识 → 按跟随本机处理"));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
