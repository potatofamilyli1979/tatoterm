#include "app/upgradedialog.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

#include "style/theme.h"
#include "update/updateinstaller.h"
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
    setWindowTitle(tr("升级"));
    setFixedWidth(560);
    UpdateService *service = UpdateService::instance();

    if (UpdateInstaller::publicKey().isEmpty()) {
        m_unsupportedReason = tr("这份构建没有内置升级签名公钥，无法校验安装包，只能用浏览器下载");
    } else if (UpdateService::installKind() == UpdateService::InstallKind::Unsupported) {
#ifdef Q_OS_WIN
        // Windows：便携版（zip 解压出来的目录）和开发构建都走这里，见 UpdateService::installKind()。
        m_unsupportedReason = tr("便携版和开发构建不能自动安装，将用浏览器下载安装包");
#else
        m_unsupportedReason = tr("开发构建不能自动安装，将用浏览器下载安装包");
#endif
    } else {
        m_installer = new UpdateInstaller(m_info, this);
        connect(m_installer, &UpdateInstaller::stateChanged, this, &UpgradeDialog::refreshFooter);
        connect(m_installer, &UpdateInstaller::downloadProgress, this, [this](qint64 received, qint64 total) {
            const QLocale locale;
            const int percent = total > 0 ? static_cast<int>(received * 100 / total) : 0;
            m_progressBar->setValue(percent);
            m_progressText = QStringLiteral("%1 / %2 · %3%")
                                 .arg(locale.formattedDataSize(received, 1, QLocale::DataSizeTraditionalFormat),
                                      locale.formattedDataSize(total, 1, QLocale::DataSizeTraditionalFormat))
                                 .arg(percent);
            refreshFooter();
        });
    }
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

    auto *currentKicker = new QLabel(tr("当前 %1").arg(UpdateService::currentVersion()), versionColumn);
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
    newVersionRowLayout->addWidget(makeBadge(m_info.mandatory ? tr("必须升级") : tr("新版本"),
                                             newVersionRow));
    if (m_info.channel == QStringLiteral("beta"))
        newVersionRowLayout->addWidget(makeBadge(tr("测试版"), newVersionRow));
    newVersionRowLayout->addStretch(1);
    versionColumnLayout->addWidget(newVersionRow);

    QStringList meta;
    if (m_info.publishedAt.isValid())
        meta << tr("%1 发布").arg(m_info.publishedAt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd")));
    if (m_info.size > 0)
        meta << QLocale().formattedDataSize(m_info.size, 1, QLocale::DataSizeTraditionalFormat);
    meta << tr("Ed25519 签名");
    versionColumnLayout->addWidget(makeMono(meta.join(QStringLiteral(" · ")), 65, versionColumn));
    infoLayout->addWidget(versionColumn, 1);

    auto *checkColumn = new QWidget(infoRow);
    auto *checkColumnLayout = new QVBoxLayout(checkColumn);
    checkColumnLayout->setContentsMargins(0, 0, 0, 0);
    checkColumnLayout->setSpacing(5);
    // 跟设置页"通用 · 自动检查更新"是同一个开关（都走 UpdateService）
    auto *autoCheckBox = new QCheckBox(tr("自动检查更新"), checkColumn);
    autoCheckBox->setChecked(service->autoCheckEnabled());
    connect(autoCheckBox, &QCheckBox::toggled, service, &UpdateService::setAutoCheckEnabled);
    checkColumnLayout->addWidget(autoCheckBox, 0, Qt::AlignRight);
    const QDateTime last = service->lastCheckedAt();
    checkColumnLayout->addWidget(
        makeMono(last.isValid() ? tr("上次检查 %1").arg(last.toString(QStringLiteral("MM-dd HH:mm")))
                                : tr("尚未检查过"),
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
    changelogLayout->addWidget(makeMono(tr("更新说明"), 60, changelogContent));
    auto *notes = new QLabel(changelogContent);
    // QLabel 自己就能渲染 Markdown（Qt::MarkdownText），不需要另起一套管线。
    // 链接交给系统浏览器打开。
    notes->setTextFormat(Qt::MarkdownText);
    notes->setText(m_info.notes.trimmed().isEmpty() ? tr("这一版没有写更新说明。") : m_info.notes);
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
    auto *footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    footerLayout->setSpacing(theme::kSpace2());

    m_progressBar = new QProgressBar(footer);
    m_progressBar->setRange(0, 100);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedHeight(6);
    footerLayout->addWidget(m_progressBar);

    auto *buttonRow = new QWidget(footer);
    auto *buttonLayout = new QHBoxLayout(buttonRow);
    buttonLayout->setContentsMargins(0, 0, 0, 0);
    buttonLayout->setSpacing(theme::kSpace2());
    m_hintLabel = makeMono(QString(), 70, buttonRow);
    m_hintLabel->setWordWrap(true);
    // 不能程序内安装时，下载地址就写在这行提示里——离线/没配 xdg-open/桌面 portal
    // 不响应的机器上，选中复制是用户唯一能拿到安装包的办法。
    m_hintLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    buttonLayout->addWidget(m_hintLabel, 1);
    m_secondaryButton = new QPushButton(buttonRow);
    theme::styleButton(m_secondaryButton, theme::ButtonVariant::Ghost);
    connect(m_secondaryButton, &QPushButton::clicked, this, &UpgradeDialog::handleSecondaryClicked);
    buttonLayout->addWidget(m_secondaryButton);
    m_primaryButton = new QPushButton(buttonRow);
    theme::styleButton(m_primaryButton, theme::ButtonVariant::Primary);
    connect(m_primaryButton, &QPushButton::clicked, this, &UpgradeDialog::handlePrimaryClicked);
    buttonLayout->addWidget(m_primaryButton);
    footerLayout->addWidget(buttonRow);
    root->addWidget(footer);
    refreshFooter();
}

UpgradeDialog *UpgradeDialog::present(const ReleaseInfo &info, QWidget *parent)
{
    // 单实例：已经开着就只提到前面。不这样的话，连点两下就是两个**几何位置完全
    // 相同**的窗口——第二个盖着第一个，看起来像"点了没反应"，窗口列表里却有两个，
    // 关掉上面那个后面还冒出一个。三个入口（左栏图标、关于页"检查更新"、消息中心
    // 的"查看并升级"）走的是同一个函数，所以三处都一并解决。
    static QPointer<UpgradeDialog> open;
    if (open != nullptr && open->releaseVersion() == info.version) {
        open->raise();
        open->activateWindow();
        return open;
    }
    if (open != nullptr) {
        // 开着的那次是另一个版本（中途又发了一版）：换成新的，别让用户对着过期
        // 版本点"升级"。delete 之后 QPointer 自己会置空。
        delete open;
    }

    auto *dialog = new UpgradeDialog(info, parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // "跳过此版本"只写 QSettings（经 UpdateService），三个入口的行为完全一样——
    // 放在这里就不用在每个入口各接一遍。
    connect(dialog, &UpgradeDialog::skipRequested, UpdateService::instance(), &UpdateService::setSkippedVersion);
    open = dialog;
    dialog->show();
    return dialog;
}

void UpgradeDialog::refreshFooter()
{
    using State = UpdateInstaller::State;
    const State state = m_installer != nullptr ? m_installer->state() : State::Idle;
    m_progressBar->setVisible(state == State::Downloading);
    m_secondaryButton->setVisible(true);
    m_secondaryButton->setEnabled(true);
    m_primaryButton->setEnabled(true);

    const QString mandatoryHint = tr("当前版本已不再受支持，需要升级后继续使用");
    if (m_installer == nullptr) {
        // 不能程序内安装：只剩"用浏览器下载"一条路。地址一并写出来——目的不是
        // 让用户去点它，而是让"浏览器打不开"的机器至少有个可复制的兜底。
        QString hint = m_info.mandatory ? mandatoryHint + QStringLiteral("。") + m_unsupportedReason
                                        : m_unsupportedReason;
        hint += tr("\n下载地址：%1").arg(m_info.assetUrl);
        m_hintLabel->setText(hint);
        m_secondaryButton->setText(tr("跳过此版本"));
        m_secondaryButton->setVisible(!m_info.mandatory); // 强制升级不给跳过
        m_primaryButton->setText(tr("下载"));
        return;
    }

    switch (state) {
    case State::Idle:
        // 初始，或者刚取消了下载
        m_hintLabel->setText(m_installer->errorString() == tr("已取消")
                                 ? tr("已取消下载")
                                 : (m_info.mandatory ? mandatoryHint : tr("下载后会先校验签名，再安装")));
        m_secondaryButton->setText(tr("跳过此版本"));
        m_secondaryButton->setVisible(!m_info.mandatory);
        m_primaryButton->setText(tr("升级"));
        break;
    case State::Downloading:
        m_hintLabel->setText(m_progressText.isEmpty() ? tr("正在下载…") : m_progressText);
        m_secondaryButton->setText(tr("取消"));
        m_primaryButton->setText(tr("下载中…"));
        m_primaryButton->setEnabled(false);
        break;
    case State::Verifying:
        m_hintLabel->setText(tr("正在校验签名…"));
        m_secondaryButton->setVisible(false);
        m_primaryButton->setText(tr("校验中…"));
        m_primaryButton->setEnabled(false);
        break;
    case State::Ready:
        if (UpdateService::installKind() == UpdateService::InstallKind::WindowsInstaller) {
            // Windows 不能边跑边换文件：安装在 TatoTerm 退出之后进行，装完由安装器重新打开。
            m_hintLabel->setText(tr("已下载并通过签名校验 · TatoTerm 会先退出，安装完成后自动重新打开"));
            m_secondaryButton->setText(tr("稍后"));
            m_primaryButton->setText(tr("退出并安装"));
            break;
        }
        m_hintLabel->setText(UpdateService::installKind() == UpdateService::InstallKind::Deb
                                 ? tr("已下载并通过签名校验 · 安装时需要系统授权")
                                 : tr("已下载并通过签名校验"));
        m_secondaryButton->setText(tr("稍后"));
        m_primaryButton->setText(tr("安装"));
        break;
    case State::Installing:
        m_hintLabel->setText(tr("正在安装 · 请勿关闭窗口"));
        // 设计稿"约定 02/03"：安装一旦开始不能取消
        m_secondaryButton->setVisible(false);
        m_primaryButton->setText(tr("安装中…"));
        m_primaryButton->setEnabled(false);
        break;
    case State::Installed:
        m_hintLabel->setText(tr("%1 已安装 · 重启后生效").arg(m_info.version));
        m_secondaryButton->setText(tr("稍后重启"));
        m_primaryButton->setText(tr("重启应用"));
        break;
    case State::Failed:
        m_hintLabel->setText(m_installer->errorString());
        m_secondaryButton->setText(tr("用浏览器下载"));
        m_primaryButton->setText(tr("重试"));
        break;
    }
}

void UpgradeDialog::handlePrimaryClicked()
{
    using State = UpdateInstaller::State;
    if (m_installer == nullptr) {
        if (openDownloadInBrowser())
            close();
        return;
    }
    switch (m_installer->state()) {
    case State::Idle:
    case State::Failed:
        m_progressText.clear();
        m_installer->startDownload(); // 缓存里有验过的包时直接到"可安装"
        break;
    case State::Ready:
        m_installer->install();
        break;
    case State::Installed:
        UpdateService::instance()->requestRestart(m_installer->restartProgram());
        close();
        break;
    case State::Downloading:
    case State::Verifying:
    case State::Installing:
        break; // 这几态主按钮是禁用的
    }
}

void UpgradeDialog::handleSecondaryClicked()
{
    using State = UpdateInstaller::State;
    const State state = m_installer != nullptr ? m_installer->state() : State::Idle;
    switch (state) {
    case State::Idle:
        emit skipRequested(m_info.version);
        close();
        break;
    case State::Downloading:
        m_installer->cancel();
        break;
    case State::Failed:
        if (openDownloadInBrowser())
            close();
        break;
    case State::Ready:     // 稍后：下载好的包留在缓存里，下次打开重新验签后直接可装
    case State::Installed: // 稍后重启
        close();
        break;
    case State::Verifying:
    case State::Installing:
        break;
    }
}

bool UpgradeDialog::openDownloadInBrowser()
{
    if (QDesktopServices::openUrl(QUrl(m_info.assetUrl)))
        return true;
    // QDesktopServices::openUrl() 返回 false = 连"交给系统打开"这一步都没成
    // (没有 xdg-open、桌面 portal 不响应……)。这时候**不能关窗口**：关了用户
    // 手里既没有安装包、也没有下载地址，看起来就是"点了下载，窗口没了，什么都
    // 没发生"。把地址留在提示行里，那一行是可选中复制的。
    m_hintLabel->setText(tr("打不开浏览器，请手动复制下载地址：\n%1").arg(m_info.assetUrl));
    return false;
}
