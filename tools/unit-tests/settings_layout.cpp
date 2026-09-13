// 设置界面的布局检查：不靠眼睛，靠测量。
//
// 起因是用户两次反馈"设置界面挤"：
//   ① 远程桌面页新加的「分辨率」和别的挤在一起 —— 真正原因是 QGridLayout 里两个
//      控件被放进了同一格（第 4 行早被"本地音频"占着），叠着画；这种错误尺寸检查
//      查不出来。
//   ② "这一页内容太多了" —— 正文区只有 622px 高，而远程桌面页最小也要 726px，
//      QStackedWidget 不报错、直接把页面压到 622，行距和说明文字全被挤在一起。
//
// 所以这个测试建的是**真的 SettingsDialog**（八个分页全在里面），逐页检查：
//   0) 没有两个控件挤在同一格里；
//   1) 每个下拉框里的每段文字都放得下（按样式量出的真实文字区比，不用猜的系数）；
//   2) 页面内容超过正文区时必须真的能滚动（而不是被压扁）；
//   3) 宽度方向不需要横向滚动；
//   4) 每一页存一张 PNG，可以直接看。
//
// 跑法（offscreen 平台会打一行 propagateSizeHints 警告，无害）：
//   tools/build_against_app.sh tools/unit-tests/settings_layout.cpp /tmp/settings_layout
//   QT_QPA_PLATFORM=offscreen /tmp/settings_layout [输出目录]
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFontComboBox>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHash>
#include <QLabel>
#include <QListWidget>
#include <QNetworkProxy>
#include <QPair>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QWidget>
#include <cstdio>

#include "app/settingsdialog.h"
#include "app/settingswidgets.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/cjkfontnormalizer.h"
#include "style/theme.h"
#include "team/teamstore.h"

static int g_failures = 0;

// 下拉框里能画文字的那块地方——由样式算出来（`SC_ComboBoxEditField`：去掉边框、
// 内边距和右边箭头之后剩下的矩形），比"控件宽乘一个拍脑袋的系数"准得多。
//
// 曾经用的是"控件宽 × 0.65"这么一个经验值，它给出过假报："1280 × 800"被算成
// "需要 80px、只有 78px 可用"（于是把空格去掉了），而按真实文字区它是 94px 里
// 放 80px，绰绰有余。去掉空格本身没坏事（标签短点更好读），但当时的理由是不成立的。
static int comboTextFieldWidth(QComboBox *combo)
{
    QStyleOptionComboBox option;
    option.initFrom(combo);
    option.currentText = combo->currentText();
    return combo->style()
        ->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo)
        .width();
}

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
static int checkGridOverlaps(QWidget *page, const QString &pageName)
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
            printf("[失败] %s：第 %d 行第 %d 列叠了 %d 个控件：%s\n", qPrintable(pageName),
                   it.key().first, it.key().second, int(it.value().size()),
                   qPrintable(it.value().join(QStringLiteral(" + "))));
            ++problems;
        }
    }
    return problems;
}

// 下拉框里的每段文字都要放得下（否则当前这一项在收起状态下会被省略号截断）。
//
// **QFontComboBox 不查**：它装的是本机所有字体名（几百个，"NotoSerifTamilSlanted
// SemiCondensed ExtraLight"这种），长度不由代码决定——在一台字体名更长的机器上
// 这个检查会无缘无故地红。app/settingssearch.cpp 的搜索也出于同样的理由跳过字体下拉框。
static int checkComboTexts(QWidget *page, const QString &pageName, int *checkedItems)
{
    int problems = 0;
    const QList<QComboBox *> combos = page->findChildren<QComboBox *>();
    for (QComboBox *combo : combos) {
        if (qobject_cast<QFontComboBox *>(combo) != nullptr)
            continue;
        const int available = comboTextFieldWidth(combo);
        for (int i = 0; i < combo->count(); ++i) {
            const QString text = combo->itemText(i);
            const int needed = QFontMetrics(combo->font()).horizontalAdvance(text);
            ++(*checkedItems);
            if (needed > available) {
                printf("[失败] %s：下拉框放不下「%s」：需要约 %dpx，文字区只有 %dpx（控件宽 %d）\n",
                       qPrintable(pageName), qPrintable(text), needed, available, combo->width());
                printf("       改法：把选项文字缩短（解释写到行下面的说明里），"
                       "或者用 makeDropdownField(..., 更宽的像素值)\n");
                ++problems;
            }
        }
    }
    return problems;
}

// 内容比正文区高的页面，必须**真的**能滚动，而不是被压扁。
//
// 这是用户第二次反馈的那个问题：远程桌面页最小高度 726px、正文区只有 622px。
// 没有滚动区时 QStackedWidget 把页面硬压到 622——不报错、不崩，只是行距和说明
// 文字被挤在一起。压扁这件事在控件几何上查不出来（布局把控件压到 sizeHint 以下
// 也照样"摆得下"），所以改查"内容最小高度 vs 视口高度 + 滚动条范围"。
static int checkPageNotSqueezed(QScrollArea *area, QWidget *page, const QString &pageName)
{
    const int needed = page->minimumSizeHint().height();
    const int viewport = area->viewport()->height();
    const bool overflow = needed > viewport;
    const bool hasScroll = area->verticalScrollBar()->maximum() > 0;
    if (overflow && !hasScroll) {
        printf("[失败] %s：内容需要 %dpx、正文区只有 %dpx，但没有滚动条（会被压扁）\n",
               qPrintable(pageName), needed, viewport);
        return 1;
    }
    if (overflow) {
        QScrollBar *bar = area->verticalScrollBar();
        if (!bar->isVisible() || bar->width() <= 0) {
            // 滚动条自己没画出来（常见于 QSS 只写了 handle 没写 width），
            // 那就等于没滚动条。
            printf("[失败] %s：有可滚动范围但滚动条不可见（可见=%d 宽=%d）\n", qPrintable(pageName),
                   int(bar->isVisible()), bar->width());
            return 1;
        }
        printf("[通过] %s：内容 %dpx > 正文区 %dpx，可滚动 %dpx（滚动条宽 %dpx）\n",
               qPrintable(pageName), needed, viewport, bar->maximum(), bar->width());
    } else {
        printf("[通过] %s：内容 %dpx 放得下正文区 %dpx（不出滚动条）\n", qPrintable(pageName),
               needed, viewport);
    }
    return 0;
}

// 横向同理：设置项都不该需要左右滚动。
static int checkNoHorizontalScroll(QScrollArea *area, const QString &pageName)
{
    if (area->horizontalScrollBar()->maximum() <= 0)
        return 0;
    printf("[失败] %s：需要左右滚动（横向超出 %dpx）——说明这一页比对话框正文区还宽\n",
           qPrintable(pageName), area->horizontalScrollBar()->maximum());
    return 1;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);

    // 不发任何真实请求。这台机器上有应用级代理（见 tools/assist-tests/README.md
    // 里记的那次"connection refused"），同步客户端一登录就会去连，禁掉更干净。
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));

    // **必须加载真实样式表与字体**：标题栏高度（38px）、设置行的行高（44/40）、
    // 字号（13.5/12px）、#RowHint 之类的尺寸全在 assets/qss/*.qss 里。不加载的话
    // 量到的是 Qt 默认样式下的尺寸（正文区高 629 而不是 622），跟应用里对不上。
    // 顺序照抄 main.cpp：注册自带字体（含中文字体）-> 规范化中文字体宽度 -> 样式表。
    theme::registerBundledFonts();
    theme::normalizeCjkFontWidth();
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);

    // 这些 store 的构造函数都不碰磁盘/网络（要显式调 open() 才动文件），
    // 所以可以安全地在测试里建一整个设置对话框。
    ProfileStore profileStore;
    CredentialStore credentials;
    SyncClient syncClient(&profileStore, &credentials);
    TrustStore trustStore;
    KbDocumentStore kbStore;
    TeamStore teamStore;

    SettingsDialog dialog(&profileStore, &credentials, &syncClient, &trustStore, &kbStore, &teamStore);
    dialog.show();
    QCoreApplication::processEvents();

    auto *stack = dialog.findChild<QStackedWidget *>(QStringLiteral("SettingsPane"));
    auto *nav = dialog.findChild<QListWidget *>(QStringLiteral("SettingsNavList"));
    if (stack == nullptr || nav == nullptr) {
        printf("[失败] 找不到 #SettingsPane 或 #SettingsNavList（对话框结构变了？）\n");
        return 1;
    }
    printf("[信息] 卡片 %dx%d，正文区 %dx%d，共 %d 个分页\n", dialog.width(), dialog.height(),
           stack->width(), stack->height(), stack->count());

    const QString outDir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("/tmp");
    QDir().mkpath(outDir);

    int checkedItems = 0;
    for (int i = 0; i < stack->count(); ++i) {
        nav->setCurrentRow(i);
        QCoreApplication::processEvents();

        auto *area = qobject_cast<QScrollArea *>(stack->currentWidget());
        if (area == nullptr) {
            printf("[失败] 第 %d 页没有滚动容器（wrapScrollablePage 漏了？）\n", i);
            ++g_failures;
            continue;
        }
        QWidget *page = settingswidgets::pageContent(area);
        const QString name = nav->item(i) != nullptr ? nav->item(i)->text()
                                                     : QStringLiteral("第 %d 页").arg(i);

        g_failures += checkGridOverlaps(page, name);
        g_failures += checkComboTexts(page, name, &checkedItems);
        g_failures += checkPageNotSqueezed(area, page, name);
        g_failures += checkNoHorizontalScroll(area, name);

        const QString png = QStringLiteral("%1/settings-page-%2.png").arg(outDir).arg(i);
        if (!dialog.grab().save(png))
            printf("[信息] 渲染结果保存失败：%s\n", qPrintable(png));

        // 装不下的页面再存一张滚到底部的图：光看"能不能滚"不够，还要看滚到
        // 底之后最后那一节有没有被裁一半（截图能一眼看出来，测量不能）。
        if (area->verticalScrollBar()->maximum() > 0) {
            area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
            QCoreApplication::processEvents();
            const QString bottom = QStringLiteral("%1/settings-page-%2-bottom.png").arg(outDir).arg(i);
            dialog.grab().save(bottom);
            area->verticalScrollBar()->setValue(0);
            QCoreApplication::processEvents();
        }
    }

    printf("[信息] 共检查 %d 段下拉框选项文字，PNG 存到 %s/settings-page-*.png\n", checkedItems,
           qPrintable(outDir));
    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
