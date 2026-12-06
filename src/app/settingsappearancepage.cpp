#include "app/settingsappearancepage.h"

#include <QComboBox>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <functional>

#include "app/settingswidgets.h"
#include "style/theme.h"

namespace
{

// 主题预览卡片——点击整块都算选中(不只是点单选钮)，见 readme.md 动态属性
// 表的 selected 约定。跟 team/teamdetailpanel.cpp 的 ClickableLabel 是同一种
// "自绘可点 widget，回调用 std::function"手法，这里换成整个卡片可点。
class ThemeChoiceCard : public QWidget
{
public:
    ThemeChoiceCard(const QString &label, QWidget *preview, QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("ChoiceCard"));
        setAttribute(Qt::WA_StyledBackground, true);
        setCursor(Qt::PointingHandCursor);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(theme::kSpace2(), theme::kSpace2(), theme::kSpace2(), theme::kSpace2());
        layout->setSpacing(theme::kSpace2());
        preview->setParent(this);
        layout->addWidget(preview);
        auto *text = new QLabel(label, this);
        text->setAlignment(Qt::AlignCenter);
        layout->addWidget(text);
    }

    std::function<void()> onClick;

    void setSelected(bool selected)
    {
        setProperty("selected", selected);
        style()->unpolish(this);
        style()->polish(this);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
        QWidget::mousePressEvent(event);
    }
};

QWidget *makeSplitPreview(QWidget *parent)
{
    auto *preview = new QWidget(parent);
    preview->setFixedHeight(56);
    auto *layout = new QHBoxLayout(preview);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *light = new QWidget(preview);
    light->setStyleSheet(QStringLiteral("background: #f2f2f3;"));
    auto *dark = new QWidget(preview);
    dark->setStyleSheet(QStringLiteral("background: #17191a;"));
    layout->addWidget(light);
    layout->addWidget(dark);
    return preview;
}

QWidget *makeSolidPreview(QWidget *parent, const QString &hex)
{
    auto *preview = new QWidget(parent);
    preview->setFixedHeight(56);
    preview->setStyleSheet(QStringLiteral("background: %1;").arg(hex));
    return preview;
}

} // namespace

SettingsAppearancePage::SettingsAppearancePage(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace6());

    // ── 主题 ──
    auto *themeSection = new QVBoxLayout();
    themeSection->setSpacing(theme::kSpace3());
    themeSection->addWidget(settingswidgets::makeSectionHeading(this, tr("主题")));

    auto *cardsGrid = new QGridLayout();
    cardsGrid->setSpacing(theme::kSpace3());
    auto *systemCard = new ThemeChoiceCard(tr("跟随系统"), makeSplitPreview(this), this);
    auto *lightCard = new ThemeChoiceCard(tr("浅色"), makeSolidPreview(this, QStringLiteral("#f2f2f3")), this);
    auto *darkCard = new ThemeChoiceCard(tr("深色"), makeSolidPreview(this, QStringLiteral("#17191a")), this);
    auto *contrastCard =
        new ThemeChoiceCard(tr("高对比度"), makeSolidPreview(this, QStringLiteral("#000000")), this);
    contrastCard->setToolTip(tr("黑底白字、黄色强调，适合低视力或强光环境"));
    cardsGrid->addWidget(systemCard, 0, 0);
    cardsGrid->addWidget(lightCard, 0, 1);
    cardsGrid->addWidget(darkCard, 0, 2);
    cardsGrid->addWidget(contrastCard, 0, 3);

    auto refreshSelection = [systemCard, lightCard, darkCard, contrastCard]() {
        const QString mode = theme::colorSchemeOverride();
        systemCard->setSelected(mode != QStringLiteral("light") && mode != QStringLiteral("dark")
                                && mode != QStringLiteral("high-contrast"));
        lightCard->setSelected(mode == QStringLiteral("light"));
        darkCard->setSelected(mode == QStringLiteral("dark"));
        contrastCard->setSelected(mode == QStringLiteral("high-contrast"));
    };
    systemCard->onClick = [refreshSelection]() {
        theme::setColorSchemeOverride(QStringLiteral("system"));
        refreshSelection();
    };
    lightCard->onClick = [refreshSelection]() {
        theme::setColorSchemeOverride(QStringLiteral("light"));
        refreshSelection();
    };
    darkCard->onClick = [refreshSelection]() {
        theme::setColorSchemeOverride(QStringLiteral("dark"));
        refreshSelection();
    };
    contrastCard->onClick = [refreshSelection]() {
        theme::setColorSchemeOverride(QStringLiteral("high-contrast"));
        refreshSelection();
    };
    refreshSelection();

    themeSection->addLayout(cardsGrid);
    root->addLayout(themeSection);

    // ── 界面(缩放/界面字体/中文字体/文档字体真接生效，见头文件注释) ──
    auto *uiSection = new QVBoxLayout();
    uiSection->setSpacing(theme::kSpace2());
    uiSection->addWidget(settingswidgets::makeSectionHeading(this, tr("界面")));
    auto *uiRows = new QVBoxLayout();
    uiRows->setContentsMargins(0, 0, 0, 0);
    uiRows->setSpacing(0);

    // QFontComboBox 而不是手写候选列表——直接列这台机器上真实安装的字体，
    // 保证选出来的一定能用，不用猜这台机器装没装某个特定字体名。选中的字体
    // 族名整个当 theme::setUiHeadingFontFamily() 的覆盖值写进去，插到
    // headingFont() 原有的 Barlow 候选族最前面(见 theme.cpp 的实现)；选
    // "Barlow"本身等价于不设覆盖(它就是原候选族第一位)，不用特殊处理。
    auto *fontCombo = new QFontComboBox(this);
    settingswidgets::applyFontPreviewDelegate(fontCombo);
    // 没选过时显示真正生效的那一款：平台默认(Windows 是 Segoe UI)，没有平台默认
    // (Linux)时是 Barlow Condensed。
    const QString savedFamily = theme::uiHeadingFontFamily();
    const QString effectiveFamily =
        !savedFamily.isEmpty() ? savedFamily
                               : (!theme::platformDefaultUiFontFamily().isEmpty() ? theme::platformDefaultUiFontFamily()
                                                                                  : QStringLiteral("Barlow Condensed"));
    fontCombo->setCurrentFont(QFont(effectiveFamily));
    connect(fontCombo, &QFontComboBox::currentFontChanged, this,
            [](const QFont &font) { theme::setUiHeadingFontFamily(font.family()); });
    uiRows->addWidget(settingswidgets::makeSettingsRow(this, tr("界面字体"),
                                                        tr("改动后需重启应用"), fontCombo));

    // 中文字体。跟上面的界面字体**不是二选一**：两个族一起写进字体列表，
    // 拉丁字符用界面字体（默认 Barlow Condensed），汉字按字符回退到这里选的
    // 这一款（见 theme.cpp 的 applyFontFamilyOverride()）。
    // setWritingSystem(SimplifiedChinese) 让下拉框只列本机真的带中文字形的
    // 字体——列一个没有汉字的字体进来，选了等于没选（**随包带的未来荧黑也在
    // 这个列表里**：应用字体同样进 QFontDatabase，所以不装也一样能选到）。
    // 没设过时显示的是**真正生效的那一款**（内置的未来荧黑），不是以前那个
    // 写死的 "Noto Sans CJK SC"——那个只在没装内置字体时才是实际用的。
    auto *cjkCombo = new QFontComboBox(this);
    cjkCombo->setWritingSystem(QFontDatabase::SimplifiedChinese);
    settingswidgets::applyFontPreviewDelegate(cjkCombo);
    const QString savedCjk = theme::uiCjkFontFamily();
    // 没选过时：平台默认(Windows 是微软雅黑)优先，Linux 没有平台默认，显示内置那款。
    const QString effectiveCjk = !savedCjk.isEmpty() ? savedCjk
                                 : !theme::platformDefaultCjkFontFamily().isEmpty()
                                     ? theme::platformDefaultCjkFontFamily()
                                     : theme::defaultCjkFontFamily();
    cjkCombo->setCurrentFont(QFont(effectiveCjk.isEmpty() ? QStringLiteral("Noto Sans CJK SC")
                                                            : effectiveCjk));
    connect(cjkCombo, &QFontComboBox::currentFontChanged, this,
            [](const QFont &font) { theme::setUiCjkFontFamily(font.family()); });
    uiRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("中文字体"), tr("与界面字体搭配使用，汉字走这一款；改动后需重启应用"),
        cjkCombo));

    // 文档字体——知识库里的文档正文都用这一款：编辑器普通(预览)模式、源码
    // 模式，以及团队共享那一边的只读正文(sharedkbview.cpp 的 #KbSharedBody)。
    // 以前这几处不是一个东西：普通模式跟着上面那个界面字体走、源码模式是
    // 写死的等宽族，同一个文档切一下模式、或者换个入口看，字体就变了；现在
    // 它们都读 QSS 里那条共用的 font-family 声明，由
    // theme::setUiDocumentFontFamily() 决定(见 theme.cpp 的
    // applyDocumentFontOverride())。
    // 这个下拉框**不加** setWritingSystem()/setFontFilters(MonospacedFonts)
    // 之类的过滤：普通模式编辑的是 markdown 正文，用户完全可能想用一款比例
    // 字体，限制成等宽反而把选择变少。
    // 没设过时显示"当前真正生效的那一款"——QSS 里那条候选族的首选 IBM Plex
    // Mono 是设计稿走 Google Fonts CDN 引入的、没随包分发，装没装看发行版，
    // 所以直接用 QFontInfo 解析后的族名，不然下拉框可能指着一个本机并不存在
    // 的族名。
    auto *docCombo = new QFontComboBox(this);
    settingswidgets::applyFontPreviewDelegate(docCombo);
    const QString savedDoc = theme::uiDocumentFontFamily();
    docCombo->setCurrentFont(
        QFont(savedDoc.isEmpty() ? theme::defaultDocumentFontFamily() : savedDoc));
    connect(docCombo, &QFontComboBox::currentFontChanged, this,
            [](const QFont &font) { theme::setUiDocumentFontFamily(font.family()); });
    uiRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("文档字体"),
        tr("知识库文档的正文都用这一款（编辑器两个模式与共享浏览）；改动后需重启应用"),
        docCombo));

    // 只缩放字体(theme::monoFont()/headingFont() 参数化函数 + QSS
    // font-size 一次性替换)，不碰面板宽度/窗口尺寸这类结构性常量——原因见
    // docs/ARCHITECTURE.md 外观这一轮的取舍说明。不做实时生效，跟"改动后
    // 需重启窗口"这句已经写好的提示一致。
    static const int kZoomValues[] = {90, 100, 110, 125};
    int zoomIndex = 1; // 100% 兜底
    for (int i = 0; i < 4; ++i) {
        if (kZoomValues[i] == theme::zoomPercent())
            zoomIndex = i;
    }
    auto *zoomSeg = settingswidgets::makeSegmented(
        this, {QStringLiteral("90%"), QStringLiteral("100%"), QStringLiteral("110%"), QStringLiteral("125%")},
        zoomIndex, [](int index) { theme::setZoomPercent(kZoomValues[index]); });
    auto *zoomRow = settingswidgets::makeSettingsRow(this, tr("缩放"),
                                                       tr("改动后需重启应用"), zoomSeg);
    settingswidgets::markLastRow(zoomRow);
    uiRows->addWidget(zoomRow);

    // "信息密度"(紧凑/适中/宽松，缩放 kSpace1/2/3/4/6/8 间距)这一轮做过又
    // 撤了——实测哪怕把系数从 ±20% 加大到 ±35%，间距这一档的可调空间本来
    // 就小(最大的 kSpace8 也只有 27px)，肉眼感知不到差异，你反馈"没变化，
    // 这个功能不要了"之后整个移除，不留一个"选了但看不出效果"的死功能在
    // 设置页里。theme::kSpaceN() 底层还是函数形态(而不是改回 constexpr)，
    // 纯粹是因为全项目 211 处调用点已经是函数调用写法，见 theme.h 里
    // kSpace1() 声明处的注释。

    uiSection->addLayout(uiRows);
    root->addLayout(uiSection);

    // "缩放/界面字体/中文字体/文档字体"都是"改动后需重启应用"——这个应用
    // 默认"关闭窗口时"是最小化到托盘(见 sessionwindow.cpp)，光关窗口再打开
    // 根本不会重新构造任何 widget，更谈不上重读一遍 QSettings，必须整个进程
    // 退出重启才会生效。光靠文字提示不够直观，配一个"立即重启应用"按钮直接
    // 帮用户做这一步。这一行是跟通用页的"界面语言"共用的，逻辑见
    // settingswidgets.h 里 makeRestartRow() 的说明。
    root->addWidget(settingswidgets::makeRestartRow(
        this, tr("缩放/字体改完不会立刻生效，需要重启应用")));

    root->addStretch(1);
}
