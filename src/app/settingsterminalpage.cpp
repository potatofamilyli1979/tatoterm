#include "app/settingsterminalpage.h"

#include "terminal/experimental/termwidget.h"

#include <QComboBox>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QVBoxLayout>

#include "app/settingsswitch.h"
#include "app/settingswidgets.h"
#include "style/theme.h"

namespace
{
constexpr int kDefaultFontSize = 11;
constexpr int kDefaultScrollback = 10000;
} // namespace

SettingsTerminalPage::SettingsTerminalPage(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace6());

    QSettings settings;

    // ── 字体 ──
    auto *fontSection = new QVBoxLayout();
    fontSection->setSpacing(theme::kSpace2());
    fontSection->addWidget(settingswidgets::makeSectionHeading(this, tr("字体")));
    auto *fontRows = new QVBoxLayout();
    fontRows->setContentsMargins(0, 0, 0, 0);
    fontRows->setSpacing(0);

    auto *fontRowControl = new QWidget(this);
    auto *fontRowLayout = new QHBoxLayout(fontRowControl);
    fontRowLayout->setContentsMargins(0, 0, 0, 0);
    fontRowLayout->setSpacing(theme::kSpace2());
    auto *fontCombo = new QFontComboBox(fontRowControl);
    fontCombo->setFixedWidth(200);
    // 终端字体必须是等宽的(见 QWidget 全局规则里 #TerminalHost 那条注释——
    // 比例字体会导致终端里字符错位重叠)，QFontComboBox 自带的过滤器直接
    // 把非等宽字体从下拉列表里剔除，不需要自己按 QFontDatabase::isFixedPitch()
    // 过滤一遍。
    fontCombo->setFontFilters(QFontComboBox::MonospacedFonts);
    settingswidgets::applyFontPreviewDelegate(fontCombo);
    const QString savedFamily = settings.value(QStringLiteral("terminal/fontFamily")).toString();
    if (!savedFamily.isEmpty())
        fontCombo->setCurrentFont(QFont(savedFamily));
    // 数值用输入框而非步进器——设计稿"分页通用约定"明确写了这一条，跟
    // QSpinBox 天然带的加减按钮不是一回事；QLineEdit 也顺带绕开了 QSpinBox
    // 的加减按钮箭头这一挂"子控件级"QSS 覆盖在非 Fusion 系统 style 下不生效
    // 的坑(见 main.cpp 里强制 Fusion style 的注释，那是另一层兜底，这里选
    // 对控件本身也不依赖那层兜底)。
    auto *sizeEdit = new QLineEdit(fontRowControl);
    sizeEdit->setFixedWidth(72);
    sizeEdit->setValidator(new QIntValidator(6, 72, sizeEdit));
    sizeEdit->setText(QString::number(settings.value(QStringLiteral("terminal/fontSize"), kDefaultFontSize).toInt()));
    connect(fontCombo, &QFontComboBox::currentFontChanged, this, [](const QFont &font) {
        QSettings s;
        s.setValue(QStringLiteral("terminal/fontFamily"), font.family());
    });
    connect(sizeEdit, &QLineEdit::editingFinished, this, [sizeEdit]() {
        QSettings s;
        s.setValue(QStringLiteral("terminal/fontSize"), sizeEdit->text().toInt());
    });
    fontRowLayout->addWidget(fontCombo, 1);
    fontRowLayout->addWidget(sizeEdit);
    auto *fontRow = settingswidgets::makeSettingsRow(this, tr("字体与字号"), QString(), fontRowControl);
    settingswidgets::markLastRow(fontRow);
    fontRows->addWidget(fontRow);
    fontSection->addLayout(fontRows);
    root->addLayout(fontSection);

    // ── 配色方案 ──
    // 设计稿画的是一排色块(Swatch)，这里简化成下拉框——QTermWidget 没有
    // 公开"某个配色方案的预览色"这种查询接口，要拿到色块颜色得实例化一个
    // QTermWidget 再读它的调色板，为一个下拉框的视觉效果不值得这么做；计划
    // 原文对这一项的描述本身就是"populate a dropdown"，下拉框已经是符合
    // 计划要求的最终形态，不是权宜简化。
    auto *schemeSection = new QVBoxLayout();
    schemeSection->setSpacing(theme::kSpace2());
    schemeSection->addWidget(settingswidgets::makeSectionHeading(this, tr("配色方案")));
    auto *schemeCombo = new QComboBox(this);
    schemeCombo->setFixedWidth(220);
    // "TatoTerm" 是打包进 qrc 资源的内置配色(:/colorschemes/TatoTerm.colorscheme)，
    // 不在磁盘的方案目录里，手动加一条占最前面的位置；见 TermWidget::
    // applyColorScheme() 对这个名字的特判。
    //
    // 其余的从 TermWidget::availableColorSchemes() 枚举——**必须跟渲染那边用
    // 同一份搜索路径**，否则会出现"下拉框里列得出来、选了却不生效"。原来这里
    // 调的是 QTermWidget::availableColorSchemes()。
    schemeCombo->addItem(QStringLiteral("TatoTerm"));
    for (const QString &name : TermWidget::availableColorSchemes()) {
        if (name != QStringLiteral("TatoTerm"))
            schemeCombo->addItem(name);
    }
    const QString savedScheme =
        settings.value(QStringLiteral("terminal/colorScheme"), QStringLiteral("TatoTerm")).toString();
    const int schemeIndex = schemeCombo->findText(savedScheme);
    schemeCombo->setCurrentIndex(schemeIndex >= 0 ? schemeIndex : 0);
    connect(schemeCombo, &QComboBox::currentTextChanged, this, [](const QString &text) {
        QSettings s;
        s.setValue(QStringLiteral("terminal/colorScheme"), text);
    });
    auto *schemeRow = settingswidgets::makeSettingsRow(this, tr("终端配色"), QString(), schemeCombo);
    settingswidgets::markLastRow(schemeRow);
    schemeSection->addWidget(schemeRow);
    root->addLayout(schemeSection);

    // ── 行为 ──
    auto *behaviorSection = new QVBoxLayout();
    behaviorSection->setSpacing(theme::kSpace2());
    behaviorSection->addWidget(settingswidgets::makeSectionHeading(this, tr("行为")));
    auto *behaviorRows = new QVBoxLayout();
    behaviorRows->setContentsMargins(0, 0, 0, 0);
    behaviorRows->setSpacing(0);

    auto *scrollbackEdit = new QLineEdit(this);
    scrollbackEdit->setFixedWidth(120);
    scrollbackEdit->setValidator(new QIntValidator(100, 1000000, scrollbackEdit));
    scrollbackEdit->setText(
        QString::number(settings.value(QStringLiteral("terminal/scrollbackLines"), kDefaultScrollback).toInt()));
    connect(scrollbackEdit, &QLineEdit::editingFinished, this, [scrollbackEdit]() {
        QSettings s;
        s.setValue(QStringLiteral("terminal/scrollbackLines"), scrollbackEdit->text().toInt());
    });
    behaviorRows->addWidget(
        settingswidgets::makeSettingsRow(this, tr("回滚行数"), QString(), scrollbackEdit));

    auto *cursorRowControl = new QWidget(this);
    auto *cursorRowLayout = new QHBoxLayout(cursorRowControl);
    cursorRowLayout->setContentsMargins(0, 0, 0, 0);
    cursorRowLayout->setSpacing(theme::kSpace3());
    const QString savedCursorShape =
        settings.value(QStringLiteral("terminal/cursorShape"), QStringLiteral("block")).toString();
    const int cursorIndex =
        savedCursorShape == QStringLiteral("bar") ? 1 : (savedCursorShape == QStringLiteral("underline") ? 2 : 0);
    auto *cursorSeg = settingswidgets::makeSegmented(
        cursorRowControl, {tr("块状"), tr("竖线"), tr("下划线")}, cursorIndex,
        [](int index) {
            QSettings s;
            s.setValue(QStringLiteral("terminal/cursorShape"),
                       index == 1 ? QStringLiteral("bar") : (index == 2 ? QStringLiteral("underline")
                                                                         : QStringLiteral("block")));
        });
    auto *blinkSwitch = new SettingsSwitch(cursorRowControl);
    blinkSwitch->setChecked(settings.value(QStringLiteral("terminal/cursorBlink"), false).toBool());
    connect(blinkSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("terminal/cursorBlink"), checked);
    });
    cursorRowLayout->addWidget(cursorSeg);
    cursorRowLayout->addWidget(blinkSwitch);
    behaviorRows->addWidget(settingswidgets::makeSettingsRow(this, tr("光标"), QString(), cursorRowControl));

    auto *middleClickSwitch = new SettingsSwitch(this);
    // QTermWidget 没有专门的"选中即复制"开关，但有 copyAvailable(bool)信号
    // (选区非空时置 true)+ copyClipboard()槽——效果等价，见
    // terminalsessionbase.cpp 里 terminal/copyOnSelect 的读取点。中键粘贴走
    // QTermWidget 自己的默认行为(读系统 selection 剪贴板)，这个开关只管
    // "选中要不要顺带写进系统剪贴板"这一半。
    middleClickSwitch->setChecked(settings.value(QStringLiteral("terminal/copyOnSelect"), false).toBool());
    connect(middleClickSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("terminal/copyOnSelect"), checked);
    });
    behaviorRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("选中即复制"), tr("中键粘贴仅 Linux 默认开启"), middleClickSwitch));

    auto *confirmPasteSwitch = new SettingsSwitch(this);
    confirmPasteSwitch->setChecked(settings.value(QStringLiteral("terminal/confirmMultilinePaste"), true).toBool());
    connect(confirmPasteSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("terminal/confirmMultilinePaste"), checked);
    });
    behaviorRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("粘贴多行前确认"), tr("超过 3 行或含换行时提示，防误粘命令"),
        confirmPasteSwitch));

    auto *promptSwitch = new SettingsSwitch(this);
    promptSwitch->setChecked(settings.value(QStringLiteral("terminal/notifyInteractivePrompt"), true).toBool());
    connect(promptSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("terminal/notifyInteractivePrompt"), checked);
    });
    behaviorRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("等待输入时通知"), tr("窗口不在前台时，识别到确认/密码/验证码提示就通知"),
        promptSwitch));

    const QString savedBell = settings.value(QStringLiteral("terminal/bellMode"), QStringLiteral("visual")).toString();
    const int bellIndex =
        savedBell == QStringLiteral("off") ? 0 : (savedBell == QStringLiteral("sound") ? 2 : 1);
    auto *bellSeg = settingswidgets::makeSegmented(
        this, {tr("关闭"), tr("视觉"), tr("声音")}, bellIndex, [](int index) {
            QSettings s;
            s.setValue(QStringLiteral("terminal/bellMode"),
                       index == 0 ? QStringLiteral("off") : (index == 2 ? QStringLiteral("sound")
                                                                         : QStringLiteral("visual")));
        });
    auto *bellRow = settingswidgets::makeSettingsRow(this, tr("铃声"), QString(), bellSeg);
    settingswidgets::markLastRow(bellRow);
    behaviorRows->addWidget(bellRow);

    behaviorSection->addLayout(behaviorRows);
    root->addLayout(behaviorSection);

    root->addStretch(1);
}
