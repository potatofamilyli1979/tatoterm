#include "app/upgradedialog.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

#include "style/theme.h"
#include "update/updateservice.h"

namespace
{
QFrame *makeDivider(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    theme::styleDynamic(line, [line]() {
        line->setStyleSheet(QStringLiteral("background: %1; max-height: 1px; border: none;")
                                 .arg(theme::cssRgba(theme::dividerColor())));
    });
    return line;
}

QLabel *makeMono(const QString &text, int alpha, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setFont(theme::monoFont(8));
    theme::styleDynamic(label, [label, alpha]() {
        label->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(alpha))));
    });
    return label;
}

QLabel *makeBadge(const QString &text, QWidget *parent)
{
    auto *badge = new QLabel(text, parent);
    theme::styleDynamic(badge, [badge]() {
        badge->setStyleSheet(QStringLiteral("background: %1; color: %2; font-size: 11px; padding: 3px 10px;")
                                  .arg(theme::accent100().name(), theme::accent800().name()));
    });
    return badge;
}
} // namespace

UpgradeDialog::UpgradeDialog(const ReleaseInfo &info, QWidget *parent) : FramelessDialog(parent), m_info(info)
{
    setWindowTitle(QStringLiteral("升级"));
    setFixedWidth(560);
    UpdateService *service = UpdateService::instance();
    auto *root = bodyLayout();

    // ==== 版本对比行：当前版本 → 新版本 | 自动检查更新 ====
    auto *infoRow = new QWidget(this);
    auto *infoLayout = new QHBoxLayout(infoRow);
    infoLayout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    infoLayout->setSpacing(theme::kSpace4());

    auto *versionColumn = new QWidget(infoRow);
    auto *versionColumnLayout = new QVBoxLayout(versionColumn);
    versionColumnLayout->setContentsMargins(0, 0, 0, 0);
    versionColumnLayout->setSpacing(4);

    auto *currentKicker = new QLabel(QStringLiteral("当前 %1").arg(UpdateService::currentVersion()), versionColumn);
    currentKicker->setFont(theme::monoFont(8));
    theme::styleDynamic(currentKicker, [currentKicker]() {
        currentKicker->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent700().name()));
    });
    versionColumnLayout->addWidget(currentKicker);

    auto *newVersionRow = new QWidget(versionColumn);
    auto *newVersionRowLayout = new QHBoxLayout(newVersionRow);
    newVersionRowLayout->setContentsMargins(0, 0, 0, 0);
    newVersionRowLayout->setSpacing(theme::kSpace2());
    auto *newVersionLabel = new QLabel(m_info.version, newVersionRow);
    // **字号必须走样式表，setFont() 在这里不起作用**：全局 qss 有一条
    // QWidget { font-size: 14px }，样式表设的字体属性会覆盖 setFont()。
    // 原来这里就是 setFont(headingFont(28))，截图一看——大号版本号渲染成了
    // 跟正文一样大。
    newVersionLabel->setStyleSheet(QStringLiteral("font-size: 30px; font-weight: 600;"));
    newVersionRowLayout->addWidget(newVersionLabel);
    newVersionRowLayout->addWidget(makeBadge(m_info.mandatory ? QStringLiteral("必须升级") : QStringLiteral("新版本"),
                                             newVersionRow));
    if (m_info.channel == QStringLiteral("beta"))
        newVersionRowLayout->addWidget(makeBadge(QStringLiteral("测试版"), newVersionRow));
    newVersionRowLayout->addStretch(1);
    versionColumnLayout->addWidget(newVersionRow);

    QStringList meta;
    if (m_info.publishedAt.isValid())
        meta << QStringLiteral("%1 发布").arg(m_info.publishedAt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd")));
    if (m_info.size > 0)
        meta << QLocale().formattedDataSize(m_info.size, 1, QLocale::DataSizeTraditionalFormat);
    meta << QStringLiteral("Ed25519 签名");
    versionColumnLayout->addWidget(makeMono(meta.join(QStringLiteral(" · ")), 65, versionColumn));
    infoLayout->addWidget(versionColumn, 1);

    auto *checkColumn = new QWidget(infoRow);
    auto *checkColumnLayout = new QVBoxLayout(checkColumn);
    checkColumnLayout->setContentsMargins(0, 0, 0, 0);
    checkColumnLayout->setSpacing(5);
    // 跟设置页"通用 · 自动检查更新"是同一个开关（都走 UpdateService）
    auto *autoCheckBox = new QCheckBox(QStringLiteral("自动检查更新"), checkColumn);
    autoCheckBox->setChecked(service->autoCheckEnabled());
    connect(autoCheckBox, &QCheckBox::toggled, service, &UpdateService::setAutoCheckEnabled);
    checkColumnLayout->addWidget(autoCheckBox, 0, Qt::AlignRight);
    const QDateTime last = service->lastCheckedAt();
    checkColumnLayout->addWidget(
        makeMono(last.isValid() ? QStringLiteral("上次检查 %1").arg(last.toString(QStringLiteral("MM-dd HH:mm")))
                                : QStringLiteral("尚未检查过"),
                 55, checkColumn),
        0, Qt::AlignRight);
    infoLayout->addWidget(checkColumn);
    root->addWidget(infoRow);
    root->addWidget(makeDivider(this));

    // ==== 更新说明：发布时写的 Markdown，原样渲染 ====
    auto *changelogScroll = new QScrollArea(this);
    changelogScroll->setFrameShape(QFrame::NoFrame);
    changelogScroll->setWidgetResizable(true);
    changelogScroll->setFixedHeight(260);
    changelogScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    changelogScroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"
                                                   "QScrollArea > QWidget > QWidget { background: transparent; }"));
    auto *changelogContent = new QWidget(changelogScroll);
    auto *changelogLayout = new QVBoxLayout(changelogContent);
    changelogLayout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    changelogLayout->setSpacing(theme::kSpace3());
    changelogLayout->addWidget(makeMono(QStringLiteral("更新说明"), 60, changelogContent));
    auto *notes = new QLabel(changelogContent);
    // QLabel 自己就能渲染 Markdown（Qt::MarkdownText），不需要另起一套管线。
    // 链接交给系统浏览器打开。
    notes->setTextFormat(Qt::MarkdownText);
    notes->setText(m_info.notes.trimmed().isEmpty() ? QStringLiteral("这一版没有写更新说明。") : m_info.notes);
    notes->setWordWrap(true);
    notes->setOpenExternalLinks(true);
    notes->setTextInteractionFlags(Qt::TextBrowserInteraction);
    changelogLayout->addWidget(notes);
    changelogLayout->addStretch(1);
    changelogScroll->setWidget(changelogContent);
    root->addWidget(changelogScroll);

    // ==== 底部：提示 + 跳过 / 下载 ====
    auto *footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("UpgradeFooter"));
    footer->setAttribute(Qt::WA_StyledBackground, true);
    // **样式表必须带选择器**。没有选择器的样式表会级联到所有子控件：原来这里
    // 就是裸的 "background: …; border-top: …"，结果主按钮的主色背景被底栏
    // 背景盖掉（看起来像被禁用了），提示文字和按钮上方也各多了一条线。
    theme::styleDynamic(footer, [footer]() {
        footer->setStyleSheet(QStringLiteral("#UpgradeFooter { background: %1; border-top: 1px solid %2; }")
                                   .arg(theme::cssRgba(theme::surface()), theme::cssRgba(theme::dividerColor())));
    });
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    footerLayout->setSpacing(theme::kSpace2());

    m_hintLabel = makeMono(m_info.mandatory ? QStringLiteral("当前版本已不再受支持，需要升级后继续使用")
                                            : QStringLiteral("将用浏览器下载安装包"),
                           70, footer);
    footerLayout->addWidget(m_hintLabel, 1);

    m_secondaryButton = new QPushButton(QStringLiteral("跳过此版本"), footer);
    theme::styleButton(m_secondaryButton, theme::ButtonVariant::Ghost);
    // 强制升级不给跳过——那正是"最低支持版本"的意义
    m_secondaryButton->setVisible(!m_info.mandatory);
    connect(m_secondaryButton, &QPushButton::clicked, this, [this]() {
        emit skipRequested(m_info.version);
        close();
    });
    footerLayout->addWidget(m_secondaryButton);

    m_primaryButton = new QPushButton(QStringLiteral("下载"), footer);
    theme::styleButton(m_primaryButton, theme::ButtonVariant::Primary);
    connect(m_primaryButton, &QPushButton::clicked, this, &UpgradeDialog::handlePrimaryClicked);
    footerLayout->addWidget(m_primaryButton);
    root->addWidget(footer);
}

void UpgradeDialog::handlePrimaryClicked()
{
    QDesktopServices::openUrl(QUrl(m_info.assetUrl));
    close();
}
