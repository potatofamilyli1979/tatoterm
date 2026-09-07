#include "app/upgradedialog.h"

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QSettings>
#include <QStringList>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

#include "style/theme.h"

namespace
{
// mock 数据——没有真正的更新服务器,版本号/日期/变更说明都是写死的,数值
// 抄自设计稿(TatoTerm UI v2.dc.html "05 升级")里给的示例。
const QString kCurrentVersion = QStringLiteral("1.5.2");
const QString kCurrentReleaseDate = QStringLiteral("2026-07-18");
const QString kNewVersion = QStringLiteral("1.6.0");
const QString kNewReleaseDate = QStringLiteral("2026-09-01");
const QString kNewVersionSizeText = QStringLiteral("48.2 MB");
constexpr double kNewVersionSizeMb = 48.2;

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

QLabel *makeSectionHeading(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setFont(theme::headingFont(16));
    return label;
}

// 只读渲染的变更说明列表——没有真正的 markdown 渲染管线,拼一段写死的
// 富文本(圆点用 accent700 上色,呼应设计稿"·"的颜色)就够了,见任务说明
// "只读渲染,不需要真正的 markdown 渲染管线"。
QLabel *makeBulletList(const QStringList &lines, QWidget *parent)
{
    QStringList htmlLines;
    htmlLines.reserve(lines.size());
    for (const QString &line : lines) {
        htmlLines << QStringLiteral("<span style=\"color:%1;\">&middot;</span>&nbsp;&nbsp;%2")
                         .arg(theme::accent700().name(), line.toHtmlEscaped());
    }
    auto *label = new QLabel(htmlLines.join(QStringLiteral("<br>")), parent);
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    return label;
}
} // namespace

UpgradeDialog::UpgradeDialog(QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(QStringLiteral("升级"));
    setFixedWidth(560);

    auto *root = bodyLayout();

    // ==== 版本对比行：当前版本/新版本 vs 自动检查更新开关 ====
    auto *infoRow = new QWidget(this);
    auto *infoLayout = new QHBoxLayout(infoRow);
    infoLayout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    infoLayout->setSpacing(theme::kSpace4());

    auto *versionColumn = new QWidget(infoRow);
    auto *versionColumnLayout = new QVBoxLayout(versionColumn);
    versionColumnLayout->setContentsMargins(0, 0, 0, 0);
    versionColumnLayout->setSpacing(4);

    auto *currentKicker =
        new QLabel(QStringLiteral("当前 %1 · %2").arg(kCurrentVersion, kCurrentReleaseDate), versionColumn);
    currentKicker->setFont(theme::monoFont(8));
    theme::styleDynamic(currentKicker, [currentKicker]() {
        currentKicker->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent700().name()));
    });
    versionColumnLayout->addWidget(currentKicker);

    auto *newVersionRow = new QWidget(versionColumn);
    auto *newVersionRowLayout = new QHBoxLayout(newVersionRow);
    newVersionRowLayout->setContentsMargins(0, 0, 0, 0);
    newVersionRowLayout->setSpacing(theme::kSpace2());
    auto *newVersionLabel = new QLabel(kNewVersion, newVersionRow);
    newVersionLabel->setFont(theme::headingFont(28));
    newVersionRowLayout->addWidget(newVersionLabel);
    auto *newBadge = new QLabel(QStringLiteral("新版本"), newVersionRow);
    theme::styleDynamic(newBadge, [newBadge]() {
        newBadge->setStyleSheet(QStringLiteral("background: %1; color: %2; font-size: 11px; padding: 3px 10px;")
                                     .arg(theme::accent100().name(), theme::accent800().name()));
    });
    newVersionRowLayout->addWidget(newBadge);
    newVersionRowLayout->addStretch(1);
    versionColumnLayout->addWidget(newVersionRow);

    auto *newVersionMeta = new QLabel(
        QStringLiteral("%1 发布 · %2 · sha256 校验").arg(kNewReleaseDate, kNewVersionSizeText), versionColumn);
    newVersionMeta->setFont(theme::monoFont(8));
    theme::styleDynamic(newVersionMeta, [newVersionMeta]() {
        newVersionMeta->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(65))));
    });
    versionColumnLayout->addWidget(newVersionMeta);

    infoLayout->addWidget(versionColumn, 1);

    auto *checkColumn = new QWidget(infoRow);
    auto *checkColumnLayout = new QVBoxLayout(checkColumn);
    checkColumnLayout->setContentsMargins(0, 0, 0, 0);
    checkColumnLayout->setSpacing(5);

    // 跟 AccountSyncDialog 的"保持登录"一样,这里用普通 QCheckBox 顶替设计
    // 稿里自绘的圆形单选点——纯视觉简化,不影响这一轮的交互形状。
    auto *autoCheckBox = new QCheckBox(QStringLiteral("自动检查更新"), checkColumn);
    autoCheckBox->setChecked(true);
    checkColumnLayout->addWidget(autoCheckBox, 0, Qt::AlignRight);

    auto *lastCheckLabel = new QLabel(
        QStringLiteral("上次检查 %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm"))), checkColumn);
    lastCheckLabel->setFont(theme::monoFont(8));
    theme::styleDynamic(lastCheckLabel, [lastCheckLabel]() {
        lastCheckLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    checkColumnLayout->addWidget(lastCheckLabel, 0, Qt::AlignRight);

    infoLayout->addWidget(checkColumn);
    root->addWidget(infoRow);
    root->addWidget(makeDivider(this));

    // ==== 更新说明：只读的"新增"/"修复"变更列表 ====
    // 设计稿用 max-height:340px + overflow:hidden 裁剪超长内容,这里用
    // QScrollArea 达到同样的效果,顺带在内容真的超长时还能滚动看全。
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

    auto *changelogKicker = new QLabel(QStringLiteral("更新说明"), changelogContent);
    theme::styleDynamic(changelogKicker, [changelogKicker]() {
        changelogKicker->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    changelogLayout->addWidget(changelogKicker);

    changelogLayout->addWidget(makeSectionHeading(QStringLiteral("新增"), changelogContent));
    changelogLayout->addWidget(makeBulletList(
        {
            QStringLiteral("知识库文档共享：团队共享与公开共享，团队共享可选只读或可编辑。"),
            QStringLiteral("团队与消息中心：创建团队、邮箱邀请、加入申请审批。"),
            QStringLiteral("终端右键菜单增加「保存到知识库」与「加入现有知识库」。"),
        },
        changelogContent));

    changelogLayout->addWidget(makeSectionHeading(QStringLiteral("修复"), changelogContent));
    changelogLayout->addWidget(makeBulletList(
        {
            QStringLiteral("SPICE 会话中 usbredir 通道在重连后不可用。"),
            QStringLiteral("Wayland 下远程桌面全屏切换后键鼠抓取失效。"),
            QStringLiteral("跳板机链路 RTT 显示为 0。"),
        },
        changelogContent));

    auto *changelogFootnote = new QLabel(QStringLiteral("只读渲染，不可编辑 · 完整变更见 CHANGELOG"), changelogContent);
    changelogFootnote->setFont(theme::monoFont(8));
    theme::styleDynamic(changelogFootnote, [changelogFootnote]() {
        changelogFootnote->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(50))));
    });
    changelogLayout->addWidget(changelogFootnote);
    changelogLayout->addStretch(1);

    changelogScroll->setWidget(changelogContent);
    root->addWidget(changelogScroll);

    // ==== 底部：进度条(仅下载中/安装中显示) + hint 文字 + 1-2 个按钮 ====
    // 同一个窗口四态只有这一条 footer 在变,见 refreshState()。Linux 下用
    // 包管理器安装的版本,设计稿在"安装中"这一态改画升级命令+复制按钮
    // (态4变体)——这一轮全程是 mock,没有真实的安装渠道可探测,伪造这个
    // 分支等于凭空编数据,不在这一轮范围内,留到有真实更新机制时再做。
    auto *footer = new QWidget(this);
    footer->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(footer, [footer]() {
        footer->setStyleSheet(QStringLiteral("background: %1; border-top: 1px solid %2;")
                                   .arg(theme::cssRgba(theme::surface()), theme::cssRgba(theme::dividerColor())));
    });
    auto *footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    footerLayout->setSpacing(theme::kSpace2());

    m_progressBar = new QProgressBar(footer);
    m_progressBar->setRange(0, 100);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedHeight(6);
    footerLayout->addWidget(m_progressBar);

    auto *footerButtonRow = new QWidget(footer);
    auto *footerButtonLayout = new QHBoxLayout(footerButtonRow);
    footerButtonLayout->setContentsMargins(0, 0, 0, 0);
    footerButtonLayout->setSpacing(theme::kSpace2());

    m_hintLabel = new QLabel(footerButtonRow);
    m_hintLabel->setFont(theme::monoFont(8));
    theme::styleDynamic(m_hintLabel, [this]() {
        m_hintLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    footerButtonLayout->addWidget(m_hintLabel, 1);

    m_secondaryButton = new QPushButton(footerButtonRow);
    theme::styleButton(m_secondaryButton, theme::ButtonVariant::Ghost);
    connect(m_secondaryButton, &QPushButton::clicked, this, &UpgradeDialog::handleSecondaryClicked);
    footerButtonLayout->addWidget(m_secondaryButton);

    m_primaryButton = new QPushButton(footerButtonRow);
    theme::styleButton(m_primaryButton, theme::ButtonVariant::Primary);
    connect(m_primaryButton, &QPushButton::clicked, this, &UpgradeDialog::handlePrimaryClicked);
    footerButtonLayout->addWidget(m_primaryButton);

    footerLayout->addWidget(footerButtonRow);
    root->addWidget(footer);

    // 下载/安装共用同一个 QTimer 模拟进度——每次 tick 前进 8~10%,到 100%
    // 后自动切到下一态(Downloading→Downloaded / Installing→Installed)。
    m_progressTimer = new QTimer(this);
    connect(m_progressTimer, &QTimer::timeout, this, [this]() {
        m_progressPercent = qMin(100, m_progressPercent + 8 + static_cast<int>(QRandomGenerator::global()->bounded(3)));
        if (m_progressPercent >= 100) {
            m_progressTimer->stop();
            if (m_state == UpgradeState::Downloading)
                m_state = UpgradeState::Downloaded;
            else if (m_state == UpgradeState::Installing)
                m_state = UpgradeState::Installed;
        }
        refreshState();
    });

    refreshState();
}

void UpgradeDialog::refreshState()
{
    const bool progressing = (m_state == UpgradeState::Downloading || m_state == UpgradeState::Installing);
    m_progressBar->setVisible(progressing);
    m_progressBar->setValue(m_progressPercent);

    switch (m_state) {
    case UpgradeState::Available:
        m_hintLabel->setText(QStringLiteral("下载后可稍后安装"));
        m_secondaryButton->setText(QStringLiteral("跳过此版本"));
        m_secondaryButton->setVisible(true);
        m_secondaryButton->setEnabled(true);
        m_primaryButton->setText(QStringLiteral("升级"));
        m_primaryButton->setEnabled(true);
        break;
    case UpgradeState::Downloading: {
        const double downloadedMb = kNewVersionSizeMb * m_progressPercent / 100.0;
        m_hintLabel->setText(QStringLiteral("%1 / %2 · %3%")
                                  .arg(QStringLiteral("%1 MB").arg(downloadedMb, 0, 'f', 1))
                                  .arg(kNewVersionSizeText)
                                  .arg(m_progressPercent));
        m_secondaryButton->setText(QStringLiteral("取消"));
        m_secondaryButton->setVisible(true);
        m_secondaryButton->setEnabled(true);
        m_primaryButton->setText(QStringLiteral("下载中…"));
        m_primaryButton->setEnabled(false);
        break;
    }
    case UpgradeState::Downloaded:
        m_hintLabel->setText(QStringLiteral("已下载并校验通过 · 安装约需 20s"));
        m_secondaryButton->setText(QStringLiteral("稍后"));
        m_secondaryButton->setVisible(true);
        m_secondaryButton->setEnabled(true);
        m_primaryButton->setText(QStringLiteral("安装"));
        m_primaryButton->setEnabled(true);
        break;
    case UpgradeState::Installing:
        m_hintLabel->setText(QStringLiteral("正在安装 · 请勿关闭窗口"));
        // 设计稿"约定 02/03"：安装不可取消,这一态不给取消按钮。
        m_secondaryButton->setVisible(false);
        m_primaryButton->setText(QStringLiteral("安装中…"));
        m_primaryButton->setEnabled(false);
        break;
    case UpgradeState::Installed:
        m_hintLabel->setText(QStringLiteral("%1 已安装 · 重启后生效").arg(kNewVersion));
        m_secondaryButton->setText(QStringLiteral("稍后重启"));
        m_secondaryButton->setVisible(true);
        m_secondaryButton->setEnabled(true);
        m_primaryButton->setText(QStringLiteral("重启应用"));
        m_primaryButton->setEnabled(true);
        break;
    }
}

void UpgradeDialog::handlePrimaryClicked()
{
    switch (m_state) {
    case UpgradeState::Available:
        m_progressPercent = 0;
        m_state = UpgradeState::Downloading;
        startProgress(200); // 下载:每 200ms 前进一截,模拟带宽
        break;
    case UpgradeState::Downloaded:
        m_progressPercent = 0;
        m_state = UpgradeState::Installing;
        startProgress(180); // 安装比下载略快,呼应 hint 文案"约需 20s"
        break;
    case UpgradeState::Installed:
        emit restartRequested();
        close();
        return;
    case UpgradeState::Downloading:
    case UpgradeState::Installing:
        return; // 主按钮此时是禁用的"下载中…/安装中…",点不到
    }
    refreshState();
}

void UpgradeDialog::handleSecondaryClicked()
{
    switch (m_state) {
    case UpgradeState::Available:
        // 设置页"通用 · 已跳过的版本"读的就是这个 key(见
        // settingsgeneralpage.cpp)——mock 场景下只有 kNewVersion 这一个版本号
        // 会被跳过，没有真实的多版本历史。
        QSettings().setValue(QStringLiteral("upgrade/skippedVersion"), kNewVersion);
        emit skipRequested();
        close();
        return;
    case UpgradeState::Downloading:
        m_progressTimer->stop();
        m_progressPercent = 0;
        m_state = UpgradeState::Available;
        break;
    case UpgradeState::Downloaded:
        close(); // "稍后"——关窗口但保留 Downloaded 态,调用方靠 currentState() 读
        return;
    case UpgradeState::Installed:
        close(); // "稍后重启"
        return;
    case UpgradeState::Installing:
        return; // 这一态没有按钮(见上面安装不可取消的注释),理论上摸不到
    }
    refreshState();
}

void UpgradeDialog::startProgress(int intervalMs)
{
    m_progressBar->setValue(m_progressPercent);
    m_progressTimer->start(intervalMs);
}
