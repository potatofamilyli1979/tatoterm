#include "app/settingsappearancepage.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QProcess>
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
    themeSection->addWidget(settingswidgets::makeSectionHeading(this, QStringLiteral("主题")));

    auto *cardsGrid = new QGridLayout();
    cardsGrid->setSpacing(theme::kSpace3());
    auto *systemCard = new ThemeChoiceCard(QStringLiteral("跟随系统"), makeSplitPreview(this), this);
    auto *lightCard = new ThemeChoiceCard(QStringLiteral("浅色"), makeSolidPreview(this, QStringLiteral("#f2f2f3")), this);
    auto *darkCard = new ThemeChoiceCard(QStringLiteral("深色"), makeSolidPreview(this, QStringLiteral("#17191a")), this);
    cardsGrid->addWidget(systemCard, 0, 0);
    cardsGrid->addWidget(lightCard, 0, 1);
    cardsGrid->addWidget(darkCard, 0, 2);

    auto refreshSelection = [systemCard, lightCard, darkCard]() {
        const QString mode = theme::colorSchemeOverride();
        systemCard->setSelected(mode != QStringLiteral("light") && mode != QStringLiteral("dark"));
        lightCard->setSelected(mode == QStringLiteral("light"));
        darkCard->setSelected(mode == QStringLiteral("dark"));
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
    refreshSelection();

    themeSection->addLayout(cardsGrid);
    root->addLayout(themeSection);

    // ── 界面(缩放/界面字体真接生效，见头文件注释) ──
    auto *uiSection = new QVBoxLayout();
    uiSection->setSpacing(theme::kSpace2());
    uiSection->addWidget(settingswidgets::makeSectionHeading(this, QStringLiteral("界面")));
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
    const QString savedFamily = theme::uiHeadingFontFamily();
    fontCombo->setCurrentFont(QFont(savedFamily.isEmpty() ? QStringLiteral("Barlow Condensed") : savedFamily));
    connect(fontCombo, &QFontComboBox::currentFontChanged, this,
            [](const QFont &font) { theme::setUiHeadingFontFamily(font.family()); });
    uiRows->addWidget(settingswidgets::makeSettingsRow(this, QStringLiteral("界面字体"),
                                                        QStringLiteral("改动后需重启应用"), fontCombo));

    // 中文字体。跟上面的界面字体**不是二选一**：两个族一起写进字体列表，
    // 拉丁字符用界面字体（默认 Barlow Condensed），汉字按字符回退到这里选的
    // 这一款（见 theme.cpp 的 applyFontFamilyOverride()）。
    // setWritingSystem(SimplifiedChinese) 让下拉框只列本机真的带中文字形的
    // 字体——列一个没有汉字的字体进来，选了等于没选。
    auto *cjkCombo = new QFontComboBox(this);
    cjkCombo->setWritingSystem(QFontDatabase::SimplifiedChinese);
    settingswidgets::applyFontPreviewDelegate(cjkCombo);
    const QString savedCjk = theme::uiCjkFontFamily();
    cjkCombo->setCurrentFont(QFont(savedCjk.isEmpty() ? QStringLiteral("Noto Sans CJK SC") : savedCjk));
    connect(cjkCombo, &QFontComboBox::currentFontChanged, this,
            [](const QFont &font) { theme::setUiCjkFontFamily(font.family()); });
    uiRows->addWidget(settingswidgets::makeSettingsRow(
        this, QStringLiteral("中文字体"), QStringLiteral("与界面字体搭配使用，汉字走这一款；改动后需重启应用"),
        cjkCombo));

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
    auto *zoomRow = settingswidgets::makeSettingsRow(this, QStringLiteral("缩放"),
                                                       QStringLiteral("改动后需重启应用"), zoomSeg);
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

    // "缩放"是"改动后需重启应用"——但这个应用默认"关闭窗口时"是最小化到
    // 托盘(见 sessionwindow.cpp)，光关窗口再打开根本不会重新构造任何
    // widget，更谈不上重新读一遍 QSettings，必须是真的整个进程退出重启
    // (托盘菜单"退出 TatoTerm"，或者干脆杀掉进程)才会生效——这一点光靠
    // 文字提示不够直观，加一个按钮直接帮用户做这一步，不用自己去找托盘
    // 图标。
    auto *restartRow = new QHBoxLayout();
    auto *restartHint = new QLabel(QStringLiteral("缩放/界面字体改完不会立刻生效，需要重启应用"), this);
    theme::styleDynamic(restartHint, [restartHint]() {
        restartHint->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    restartRow->addWidget(restartHint, 1);
    auto *restartButton = new QPushButton(QStringLiteral("立即重启应用"), this);
    theme::styleButton(restartButton, theme::ButtonVariant::Secondary);
    connect(restartButton, &QPushButton::clicked, this, []() {
        // 跟托盘菜单"退出 TatoTerm"(main.cpp 里直接连到 QApplication::quit())
        // 同一种"不逐条确认活动会话"的退出方式——用户点这个按钮就是明确要
        // 重启，语义上跟点托盘退出没有区别，不需要在这里另外弹一层确认。
        // 先 startDetached() 排好下一个进程，再退出当前这个，不能反过来
        // (反过来的话当前进程退出触发的托盘图标消失/清理，可能跟新进程
        // 抢注册单实例之类的资源，顺序上更安全的做法是新进程先起)。
        QProcess::startDetached(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1));
        QCoreApplication::quit();
    });
    restartRow->addWidget(restartButton);
    root->addLayout(restartRow);

    root->addStretch(1);
}
