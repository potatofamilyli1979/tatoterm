#include "app/accountsyncpanel.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QUrl>
#include <QVBoxLayout>

#include "core/profilestore.h"
#include "core/syncclient.h"
#include "style/theme.h"

namespace
{
QString formatLastSynced(qint64 epochSecs)
{
    if (epochSecs <= 0)
        return QCoreApplication::translate("AccountSyncPanel", "从未同步");
    const qint64 diff = QDateTime::currentSecsSinceEpoch() - epochSecs;
    if (diff < 60)
        return QCoreApplication::translate("AccountSyncPanel", "刚刚同步完成");
    if (diff < 3600)
        return QCoreApplication::translate("AccountSyncPanel", "上次完成：%1 分钟前").arg(diff / 60);
    if (diff < 86400)
        return QCoreApplication::translate("AccountSyncPanel", "上次完成：%1 小时前").arg(diff / 3600);
    return QCoreApplication::translate("AccountSyncPanel", "上次完成：%1")
        .arg(QDateTime::fromSecsSinceEpoch(epochSecs).toString(QStringLiteral("MM-dd HH:mm")));
}

// 昵称/邮箱取第一个字符当头像方块的文字，大写；中文昵称直接取首字。
QString avatarInitial(const QString &text)
{
    return text.isEmpty() ? QStringLiteral("?") : text.left(1).toUpper();
}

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
} // namespace

AccountSyncPanel::AccountSyncPanel(SyncClient *syncClient, ProfileStore *store, QWidget *parent)
    : QWidget(parent), m_syncClient(syncClient), m_store(store)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ==== 未登录：同步服务器介绍 + 登录表单 + 去浏览器注册 ====
    m_loginPage = new QWidget(this);
    auto *loginLayout = new QVBoxLayout(m_loginPage);
    loginLayout->setContentsMargins(0, 0, 0, 0);
    loginLayout->setSpacing(theme::kSpace3());

    auto *kicker = new QLabel(tr("同步服务器"), m_loginPage);
    theme::styleDynamic(kicker, [kicker]() {
        kicker->setStyleSheet(QStringLiteral("color: %1; font-weight: 600; letter-spacing: 1px;")
                                   .arg(theme::accent700().name()));
    });
    loginLayout->addWidget(kicker);

    auto *heading = new QLabel(tr("登录后同步连接与知识库"), m_loginPage);
    heading->setFont(theme::headingFont(15));
    loginLayout->addWidget(heading);

    auto *introLabel = new QLabel(tr("未登录一切照常可用，改动排在本地。密码与私钥口令始终不上传。"),
                                   m_loginPage);
    introLabel->setWordWrap(true);
    theme::styleDynamic(introLabel, [introLabel]() {
        introLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(75))));
    });
    loginLayout->addWidget(introLabel);

    auto *statusRow = new QWidget(m_loginPage);
    auto *statusRowLayout = new QHBoxLayout(statusRow);
    statusRowLayout->setContentsMargins(theme::kSpace2(), theme::kSpace2(), theme::kSpace2(), theme::kSpace2());
    statusRowLayout->setSpacing(theme::kSpace2());
    theme::styleDynamic(statusRow, [statusRow]() {
        statusRow->setStyleSheet(
            QStringLiteral("border: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    m_serverStatusDot = new QLabel(statusRow);
    m_serverStatusDot->setFixedSize(6, 6);
    m_serverStatusDot->setStyleSheet(QStringLiteral("background: %1;").arg(theme::neutral500().name()));
    statusRowLayout->addWidget(m_serverStatusDot);
    statusRowLayout->addWidget(new QLabel(tr("同步服务器"), statusRow));
    statusRowLayout->addStretch(1);
    m_serverStatusLabel = new QLabel(tr("检测中…"), statusRow);
    theme::styleDynamic(m_serverStatusLabel, [this]() {
        m_serverStatusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent700().name()));
    });
    statusRowLayout->addWidget(m_serverStatusLabel);
    // 手动重测。检测原来只在面板建好、退出登录、改服务器地址时自动跑——服务器
    // 是后来才起来的(或者网络刚恢复)，用户只能关掉设置窗口再打开才能让登录
    // 按钮亮起来。不走 refreshMode()：那会顺手清掉已经输入的密码。
    auto *recheckButton = new QPushButton(tr("重新检测"), statusRow);
    theme::styleButton(recheckButton, theme::ButtonVariant::Ghost);
    connect(recheckButton, &QPushButton::clicked, this, [this]() {
        m_serverStatusLabel->setText(tr("检测中…"));
        m_loginButton->setEnabled(false);
        m_syncClient->checkServerReachable();
    });
    statusRowLayout->addWidget(recheckButton);
    loginLayout->addWidget(statusRow);

    m_emailEdit = new QLineEdit(m_loginPage);
    m_emailEdit->setPlaceholderText(tr("邮箱"));
    loginLayout->addWidget(m_emailEdit);

    auto *passwordRow = new QWidget(m_loginPage);
    auto *passwordRowLayout = new QHBoxLayout(passwordRow);
    passwordRowLayout->setContentsMargins(0, 0, 0, 0);
    passwordRowLayout->setSpacing(theme::kSpace2());
    m_passwordEdit = new QLineEdit(passwordRow);
    m_passwordEdit->setPlaceholderText(tr("密码"));
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    passwordRowLayout->addWidget(m_passwordEdit, 1);
    m_togglePasswordButton = new QPushButton(tr("显示"), passwordRow);
    theme::styleButton(m_togglePasswordButton, theme::ButtonVariant::Ghost);
    connect(m_togglePasswordButton, &QPushButton::clicked, this, &AccountSyncPanel::togglePasswordVisibility);
    passwordRowLayout->addWidget(m_togglePasswordButton);
    loginLayout->addWidget(passwordRow);

    m_rememberMeCheck = new QCheckBox(tr("保持登录"), m_loginPage);
    m_rememberMeCheck->setChecked(true);
    loginLayout->addWidget(m_rememberMeCheck);

    m_loginStatusLabel = new QLabel(m_loginPage);
    m_loginStatusLabel->setWordWrap(true);
    theme::styleDynamic(m_loginStatusLabel, [this]() {
        m_loginStatusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    loginLayout->addWidget(m_loginStatusLabel);

    m_loginButton = new QPushButton(tr("登录"), m_loginPage);
    theme::styleButton(m_loginButton, theme::ButtonVariant::Primary);
    connect(m_loginButton, &QPushButton::clicked, this, &AccountSyncPanel::handleLoginClicked);
    loginLayout->addWidget(m_loginButton);

    auto *dividerRow = new QWidget(m_loginPage);
    auto *dividerRowLayout = new QHBoxLayout(dividerRow);
    dividerRowLayout->setContentsMargins(0, 0, 0, 0);
    dividerRowLayout->setSpacing(theme::kSpace2());
    dividerRowLayout->addWidget(makeDivider(dividerRow), 1);
    auto *dividerText = new QLabel(tr("还没有账号"), dividerRow);
    theme::styleDynamic(dividerText, [dividerText]() {
        dividerText->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    dividerRowLayout->addWidget(dividerText);
    dividerRowLayout->addWidget(makeDivider(dividerRow), 1);
    loginLayout->addWidget(dividerRow);

    auto *registerButton = new QPushButton(tr("在浏览器中注册"), m_loginPage);
    theme::styleButton(registerButton, theme::ButtonVariant::Secondary);
    connect(registerButton, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl(m_syncClient->serverBaseUrl() + QStringLiteral("/accounts/register/")));
    });
    loginLayout->addWidget(registerButton);

    auto *registerHint =
        new QLabel(tr("注册在网页里完成；注册好回到这里登录即可。"), m_loginPage);
    registerHint->setWordWrap(true);
    theme::styleDynamic(registerHint, [registerHint]() {
        registerHint->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    loginLayout->addWidget(registerHint);

    root->addWidget(m_loginPage);

    // ==== 已登录：头像/昵称 + 同步统计 + 立即同步/退出 ====
    m_syncPage = new QWidget(this);
    auto *syncLayout = new QVBoxLayout(m_syncPage);
    syncLayout->setContentsMargins(0, 0, 0, 0);
    syncLayout->setSpacing(theme::kSpace3());

    auto *headerRow = new QWidget(m_syncPage);
    auto *headerRowLayout = new QHBoxLayout(headerRow);
    headerRowLayout->setContentsMargins(0, 0, 0, 0);
    headerRowLayout->setSpacing(theme::kSpace3());
    m_avatarLabel = new QLabel(headerRow);
    m_avatarLabel->setFixedSize(48, 48);
    m_avatarLabel->setAlignment(Qt::AlignCenter);
    theme::styleDynamic(m_avatarLabel, [this]() {
        m_avatarLabel->setStyleSheet(QStringLiteral("background: %1; color: #f2f2f3; font-weight: 600;")
                                          .arg(theme::accent900().name()));
    });
    headerRowLayout->addWidget(m_avatarLabel);
    auto *nameColumn = new QWidget(headerRow);
    auto *nameColumnLayout = new QVBoxLayout(nameColumn);
    nameColumnLayout->setContentsMargins(0, 0, 0, 0);
    nameColumnLayout->setSpacing(2);
    m_nameLabel = new QLabel(nameColumn);
    m_nameLabel->setFont(theme::headingFont(14));
    nameColumnLayout->addWidget(m_nameLabel);
    m_emailSubLabel = new QLabel(nameColumn);
    theme::styleDynamic(m_emailSubLabel, [this]() {
        m_emailSubLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(65))));
    });
    nameColumnLayout->addWidget(m_emailSubLabel);
    headerRowLayout->addWidget(nameColumn, 1);
    auto *logoutButton = new QPushButton(tr("退出"), headerRow);
    theme::styleButton(logoutButton, theme::ButtonVariant::Ghost);
    connect(logoutButton, &QPushButton::clicked, m_syncClient, &SyncClient::logout);
    headerRowLayout->addWidget(logoutButton, 0, Qt::AlignTop);
    syncLayout->addWidget(headerRow);

    m_syncProgressBar = new QProgressBar(m_syncPage);
    m_syncProgressBar->setRange(0, 0); // 不确定进度——SyncClient 是整批 pull/push，没有逐条粒度
    m_syncProgressBar->setTextVisible(false);
    m_syncProgressBar->setFixedHeight(4);
    m_syncProgressBar->hide();
    syncLayout->addWidget(m_syncProgressBar);

    auto *statsCard = new QWidget(m_syncPage);
    auto *statsCardLayout = new QVBoxLayout(statsCard);
    statsCardLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    statsCardLayout->setSpacing(2);
    theme::styleDynamic(statsCard, [statsCard]() {
        statsCard->setStyleSheet(
            QStringLiteral("border: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    m_statsCountLabel = new QLabel(statsCard);
    m_statsCountLabel->setFont(theme::headingFont(20));
    statsCardLayout->addWidget(m_statsCountLabel);
    m_statsPendingLabel = new QLabel(statsCard);
    theme::styleDynamic(m_statsPendingLabel, [this]() {
        m_statsPendingLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(65))));
    });
    statsCardLayout->addWidget(m_statsPendingLabel);
    syncLayout->addWidget(statsCard);

    auto *footerRow = new QWidget(m_syncPage);
    auto *footerRowLayout = new QHBoxLayout(footerRow);
    footerRowLayout->setContentsMargins(0, 0, 0, 0);
    footerRowLayout->setSpacing(theme::kSpace2());
    m_syncStatusLabel = new QLabel(footerRow);
    theme::styleDynamic(m_syncStatusLabel, [this]() {
        m_syncStatusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    footerRowLayout->addWidget(m_syncStatusLabel, 1);
    m_syncNowButton = new QPushButton(tr("立即同步"), footerRow);
    theme::styleButton(m_syncNowButton, theme::ButtonVariant::Primary);
    connect(m_syncNowButton, &QPushButton::clicked, m_syncClient, &SyncClient::syncNow);
    footerRowLayout->addWidget(m_syncNowButton);
    syncLayout->addWidget(footerRow);

    root->addWidget(m_syncPage);

    connect(m_syncClient, &SyncClient::loginFinished, this, [this](bool ok, const QString &error) {
        m_loginButton->setEnabled(true);
        if (ok) {
            refreshMode();
        } else {
            m_loginStatusLabel->setText(error.isEmpty() ? tr("登录失败，请检查邮箱/密码") : error);
        }
    });
    connect(m_syncClient, &SyncClient::logoutFinished, this, &AccountSyncPanel::refreshMode);
    // 改了服务器地址要立刻按新地址重新检测。原来没接这个信号：没登录的时候改地址
    // 不会触发退出登录，也就没有任何东西去重测，状态和登录按钮停在旧地址的结果上，
    // 只能关掉设置窗口再打开(重建这个面板)才会重新检测。
    connect(m_syncClient, &SyncClient::serverBaseUrlChanged, this, &AccountSyncPanel::refreshMode);
    connect(m_syncClient, &SyncClient::profileUpdated, this, &AccountSyncPanel::refreshAccountHeader);
    connect(m_syncClient, &SyncClient::serverReachabilityChecked, this, [this](bool reachable) {
        m_serverStatusLabel->setText(reachable ? tr("已连通") : tr("无法连接"));
        // accent()/neutral500() 两个色阶点都是深浅模式共用同一个值(见
        // theme.h 顶部说明)，不需要包 theme::styleDynamic 跟着切换重设。
        m_serverStatusDot->setStyleSheet(
            QStringLiteral("background: %1;").arg((reachable ? theme::accent() : theme::neutral500()).name()));
        m_loginButton->setEnabled(reachable);
    });
    connect(m_syncClient, &SyncClient::syncStarted, this, [this]() {
        m_syncNowButton->setEnabled(false);
        m_syncProgressBar->show();
        m_syncStatusLabel->setText(tr("正在同步…"));
    });
    connect(m_syncClient, &SyncClient::syncFinished, this, [this](bool ok, const QString &error) {
        m_syncNowButton->setEnabled(true);
        m_syncProgressBar->hide();
        if (!m_syncClient->isLoggedIn()) {
            refreshMode(); // 登录状态失效(SyncClient::handleAuthFailure())——切回登录页
        } else if (!ok) {
            m_syncStatusLabel->setText(error);
        } else {
            refreshStatusText();
            refreshSyncStats();
        }
    });

    refreshMode();
}

void AccountSyncPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 这一页（设置 · 账号与同步）或者这个弹窗（IconRail 账号按钮）显示出来的
    // 时候重新拉一遍 /api/me/：昵称和头像是在**网页**账号管理页改的，客户端
    // 只有“已同步设备”/“管理后台”两个跳浏览器的入口，没有编辑界面。不刷的
    // 话，用户改完回到应用看到的还是旧昵称/旧头像，要等到下一轮同步（最长
    // 5 分钟）才变——“改了不实时更新、重启应用才生效”这条反馈的后半段就是
    // 这个。
    // 结果通过 profileUpdated() 回来，refreshAccountHeader() 已经连了那个
    // 信号（见构造函数），所以这里不用自己再刷一次界面。
    // 未登录时 SyncClient::refreshProfile() 是空操作。
    m_syncClient->refreshProfile();
}

void AccountSyncPanel::refreshMode()
{
    const bool loggedIn = m_syncClient->isLoggedIn();
    m_loginPage->setVisible(!loggedIn);
    m_syncPage->setVisible(loggedIn);
    if (loggedIn) {
        refreshAccountHeader();
        refreshStatusText();
        refreshSyncStats();
    } else {
        m_passwordEdit->clear();
        m_loginStatusLabel->clear();
        m_serverStatusLabel->setText(tr("检测中…"));
        m_loginButton->setEnabled(false);
        m_syncClient->checkServerReachable();
    }
    emit modeChanged();
}

void AccountSyncPanel::refreshAccountHeader()
{
    const QString nickname = m_syncClient->currentNickname();
    const QString email = m_syncClient->currentEmail();
    // 有头像就贴图，没有才退回首字母——头像来自网页账号管理页，由 SyncClient
    // 下载并缓存(见 syncclient.cpp fetchAvatar())，拿不到的情况很多(没设过、
    // 还没下载完、断网)，两条路都要走得通。
    const QPixmap avatar = m_syncClient->currentAvatar();
    if (!avatar.isNull()) {
        const int side = m_avatarLabel->width();
        // 圆形裁剪，跟图标栏那个账号按钮同一套处理；这里就地做，不为了两处
        // 复用把它抽到公共头文件——两边尺寸和用法都不一样，抽出来反而要多传
        // 一堆参数。
        const QPixmap scaled =
            avatar.scaled(side, side, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        QPixmap rounded(side, side);
        rounded.fill(Qt::transparent);
        QPainter painter(&rounded);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addEllipse(0, 0, side, side);
        painter.setClipPath(clip);
        painter.drawPixmap((side - scaled.width()) / 2, (side - scaled.height()) / 2, scaled);
        painter.end();
        m_avatarLabel->setText(QString());
        m_avatarLabel->setPixmap(rounded);
    } else {
        m_avatarLabel->setPixmap(QPixmap());
        m_avatarLabel->setText(avatarInitial(nickname.isEmpty() ? email : nickname));
    }
    m_nameLabel->setText(nickname.isEmpty() ? email : nickname);
    m_emailSubLabel->setText(email);
    m_emailSubLabel->setVisible(!nickname.isEmpty());
}

void AccountSyncPanel::refreshStatusText()
{
    m_syncStatusLabel->setText(formatLastSynced(m_syncClient->lastSyncedAt()));
}

void AccountSyncPanel::refreshSyncStats()
{
    const qint64 since = m_syncClient->lastSyncedAt();
    const int pending = m_store->groupsChangedSince(since).size() + m_store->profilesChangedSince(since).size() +
        m_store->tagsChangedSince(since).size();
    m_statsCountLabel->setText(QString::number(m_store->listProfiles().size()));
    m_statsPendingLabel->setText(pending > 0 ? tr("连接 · %1 条待同步").arg(pending)
                                              : tr("连接 · 已全部同步"));
}

void AccountSyncPanel::handleLoginClicked()
{
    if (m_emailEdit->text().trimmed().isEmpty() || m_passwordEdit->text().isEmpty()) {
        m_loginStatusLabel->setText(tr("请输入邮箱和密码"));
        return;
    }
    m_loginButton->setEnabled(false);
    m_loginStatusLabel->setText(tr("登录中…"));
    m_syncClient->login(m_emailEdit->text().trimmed(), m_passwordEdit->text(), m_rememberMeCheck->isChecked());
}

void AccountSyncPanel::togglePasswordVisibility()
{
    const bool showing = m_passwordEdit->echoMode() == QLineEdit::Normal;
    m_passwordEdit->setEchoMode(showing ? QLineEdit::Password : QLineEdit::Normal);
    m_togglePasswordButton->setText(showing ? tr("显示") : tr("隐藏"));
}
