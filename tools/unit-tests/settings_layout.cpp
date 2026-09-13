// 设置页的"控件里放不下文字"检查（离线渲染，不需要服务端、不需要真机）。
//
// 起因是用户报的一个**视觉**问题：远程桌面页新加的 RDP「分辨率」那一项跟别的
// 挤在一起。根因是这一页的下拉框统一 setFixedWidth(120)，而那两个选项的文字
//（"跟随本机 · 文字大小正常"）远超 120px —— 编译器和功能测试都看不见这种事，
// 但可以用"文字需要多宽 vs 控件实际多宽"比出来。
//
// 顺带把这一页 grab() 成 PNG（默认 /tmp/settings-remote-desktop.png），可以
// 直接看效果，不用起整个程序去点设置。
//
// 编译：tools/build_against_app.sh tools/unit-tests/settings_layout.cpp /tmp/settings_layout
// 运行：QT_QPA_PLATFORM=offscreen /tmp/settings_layout [输出.png]
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHash>
#include <QLabel>
#include <QPair>
#include <QWidget>
#include <cstdio>

#include "app/settingsremotedesktoppage.h"

static int g_failures = 0;

// 下拉框右半边留给箭头与内边距的比例。用测量值反而更脆（不同平台/样式的指标
// 不一样），而这个阈值不要求精确：要抓的是"10 个字的选项塞进 120px"这种明显
// 放不下的情况，不是差几个像素的边界。
constexpr double kChromeRatio = 0.35;

// 设置对话框内容区的可用宽度：对话框 960 - 左侧导航 194 - 两侧内边距。
constexpr int kPageWidth = 740;
constexpr int kPageHeight = 1400;

// 把控件描述成人能认出来的样子（报错时要能一眼找到是哪一个）。带的文字最有
// 用——同一个格子叠了两个控件时，光看类名根本不知道是哪个。
static QString describe(QWidget *widget)
{
    if (widget == nullptr)
        return QStringLiteral("(空)");
    if (auto *label = qobject_cast<QLabel *>(widget))
        return QStringLiteral("QLabel(\"%1\")").arg(label->text().left(24));
    if (auto *checkBox = qobject_cast<QCheckBox *>(widget))
        return QStringLiteral("QCheckBox(\"%1\")").arg(checkBox->text().left(24));
    if (auto *combo = qobject_cast<QComboBox *>(widget))
        return QStringLiteral("QComboBox(%1 项)").arg(combo->count());
    return QString::fromLatin1(widget->metaObject()->className());
}

// 同一个格子里不能有两个控件。
//
// **QGridLayout 不会为此报错**：它直接让两个控件叠在同一格画，表现出来是
// "两个东西挤在一起 / 文字互相盖住"。踩过一次：RDP 那一节新加的「分辨率」
// 被放进了 (4,0)-(4,1)，而 (4,0,1,2) 早就被"本地音频"勾选框占着——渲染出来
// 是「分辨」和「音频」重叠在一起。这种错误布局尺寸检查抓不到（叠着不改变
// sizeHint），所以单独查一遍占用情况。
static int checkGridOverlaps(QWidget *page)
{
    int problems = 0;
    const QList<QGridLayout *> grids = page->findChildren<QGridLayout *>();
    for (QGridLayout *grid : grids) {
        QHash<QPair<int, int>, QStringList> occupied;
        for (int i = 0; i < grid->count(); ++i) {
            int row = -1;
            int column = -1;
            int rowSpan = 1;
            int columnSpan = 1;
            grid->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
            QLayoutItem *item = grid->itemAt(i);
            const QString name = describe(item != nullptr ? item->widget() : nullptr);
            for (int r = row; r < row + rowSpan; ++r) {
                for (int c = column; c < column + columnSpan; ++c)
                    occupied[QPair<int, int>(r, c)] << name;
            }
        }
        for (auto it = occupied.constBegin(); it != occupied.constEnd(); ++it) {
            if (it.value().size() <= 1)
                continue;
            printf("[失败] 第 %d 行第 %d 列叠了 %d 个控件：%s\n", it.key().first, it.key().second,
                   int(it.value().size()), qPrintable(it.value().join(QStringLiteral(" + "))));
            ++problems;
        }
    }
    printf("%s 检查了 %d 个网格的格子占用\n", problems == 0 ? "[通过]" : "[失败]", int(grids.size()));
    return problems;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);

    SettingsRemoteDesktopPage page;
    page.resize(kPageWidth, kPageHeight);
    page.show(); // offscreen 平台下也要 show 才会真正走一次布局
    QCoreApplication::processEvents();

    // ── 0) 没有两个控件挤在同一格里 ──
    g_failures += checkGridOverlaps(&page);

    // ── 1) 每个下拉框里的每一段文字都要放得下 ──
    const QList<QComboBox *> combos = page.findChildren<QComboBox *>();
    int checkedItems = 0;
    for (QComboBox *combo : combos) {
        const int available = static_cast<int>(combo->width() * (1.0 - kChromeRatio));
        for (int i = 0; i < combo->count(); ++i) {
            const QString text = combo->itemText(i);
            const int needed = QFontMetrics(combo->font()).horizontalAdvance(text);
            ++checkedItems;
            const bool fits = needed <= available;
            if (!fits) {
                printf("[失败] 下拉框放不下「%s」：需要约 %dpx，实际只有 %dpx（控件宽 %d）\n",
                       qPrintable(text), needed, available, combo->width());
                printf("       改法：把选项文字缩短（解释写到行下面的说明里），"
                       "或者用 makeDropdownField(..., 更宽的像素值)\n");
                ++g_failures;
            }
        }
    }
    printf("%s %d 个下拉框、%d 段选项文字\n", g_failures == 0 ? "[通过]" : "[失败]", combos.size(),
           checkedItems);

    // ── 2) 整页的自然宽度不能超过可用宽度（否则对话框里会出现横向滚动/被裁） ──
    const int wanted = page.sizeHint().width();
    const bool pageFits = wanted <= kPageWidth;
    printf("%s 整页需要宽度 %dpx（可用 %dpx）\n", pageFits ? "[通过]" : "[失败]", wanted, kPageWidth);
    if (!pageFits)
        ++g_failures;

    // ── 3) 存一张图，方便直接看 ──
    const QString output = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                    : QStringLiteral("/tmp/settings-remote-desktop.png");
    if (page.grab().save(output))
        printf("[信息] 已保存渲染结果：%s\n", qPrintable(output));
    else
        printf("[信息] 渲染结果保存失败：%s\n", qPrintable(output));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
