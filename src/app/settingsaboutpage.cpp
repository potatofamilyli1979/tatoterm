#include "app/settingsaboutpage.h"

#include <QCoreApplication>
// 这六个宏这一轮还不存在——按计划要求，CMakeLists.txt 由另一个并发编辑的
// 人负责给它们接上真实的 -D 编译定义(project(VERSION)/各依赖库的 CMake
// 版本变量转编译期常量)，这里先给一份本地兜底定义，保证这个文件在
// CMakeLists 改动落地前也能独立编译，接上真实值后无需再改这个文件一行。
// QT_VERSION_STR 不在这个兜底名单里——它是 <QtCore/qglobal.h> 已经提供的
// 真实宏，不需要 CMake 额外定义。
#ifndef TATOTERM_VERSION_STR
#define TATOTERM_VERSION_STR "0.0.0-dev"
#endif
#ifndef QTERMWIDGET_VERSION_STR
#define QTERMWIDGET_VERSION_STR "unknown"
#endif
#ifndef FREERDP_VERSION_STR
#define FREERDP_VERSION_STR "unknown"
#endif
#ifndef SPICE_CLIENT_GLIB_VERSION_STR
#define SPICE_CLIENT_GLIB_VERSION_STR "unknown"
#endif
#ifndef VNCCLIENT_VERSION_STR
#define VNCCLIENT_VERSION_STR "unknown"
#endif
#ifndef QTKEYCHAIN_VERSION_STR
#define QTKEYCHAIN_VERSION_STR "unknown"
#endif

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPair>
#include <QPushButton>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>
#include <QVBoxLayout>
#include <QtGlobal>

#include "app/upgradedialog.h"
#include "update/updateservice.h"
#include "core/logging.h"
#include "style/theme.h"

namespace
{
QWidget *makeAboutRow(QWidget *parent, const QString &label, const QString &value, bool last = false)
{
    auto *row = new QWidget(parent);
    row->setAttribute(Qt::WA_StyledBackground, true);
    row->setObjectName(QStringLiteral("AboutRow"));
    if (last)
        row->setProperty("last", true);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::kSpace3());
    auto *labelWidget = new QLabel(label, row);
    theme::styleDynamic(labelWidget, [labelWidget]() {
        labelWidget->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(75))));
    });
    labelWidget->setFixedWidth(110);
    layout->addWidget(labelWidget);
    auto *valueWidget = new QLabel(value, row);
    valueWidget->setProperty("mono", true);
    layout->addWidget(valueWidget, 1);
    return row;
}

// 目录行多一个"打开"链接——ClickableLabel 手法照抄
// team/teamdetailpanel.cpp，这里直接内联一个 QPushButton(Ghost 变体)更省事，
// 不需要专门做成可点文字。
// openable=false：path 不是一个能在文件管理器里打开的目录(Windows 上的注册表
// 位置)，只显示文字、不给"打开"按钮。
QWidget *makeDirectoryRow(QWidget *parent, const QString &label, const QString &path, bool last = false,
                          bool openable = true)
{
    auto *row = new QWidget(parent);
    row->setAttribute(Qt::WA_StyledBackground, true);
    row->setObjectName(QStringLiteral("AboutRow"));
    if (last)
        row->setProperty("last", true);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::kSpace3());
    auto *labelWidget = new QLabel(label, row);
    theme::styleDynamic(labelWidget, [labelWidget]() {
        labelWidget->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(75))));
    });
    // 英文界面里 "Knowledge base" 比中文「知识库」长得多；74px 会把左侧
    // 标签裁成 "Knowledge bas"，路径也跟着看起来像错位。统一按 110px 留宽，
    // 中文只是多留一点空白，不影响路径显示。
    labelWidget->setFixedWidth(110);
    layout->addWidget(labelWidget);
    auto *pathWidget = new QLabel(path, row);
    pathWidget->setProperty("mono", true);
    layout->addWidget(pathWidget, 1);
    if (!openable)
        return row;
    // 这是匿名命名空间里的自由函数，没有 tr() 的上下文；用 translate() 显式
    // 给出跟类内其它条目一样的 context，译文才落在同一处。
    auto *openButton = new QPushButton(QCoreApplication::translate("SettingsAboutPage", "打开"), row);
    theme::styleButton(openButton, theme::ButtonVariant::Ghost);
    QObject::connect(openButton, &QPushButton::clicked, row, [path]() {
        QDir().mkpath(path); // 日志目录这一轮没有任何代码写入，按需建好再打开，不让按钮打开一个不存在的路径失败
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    layout->addWidget(openButton);
    return row;
}
} // namespace

SettingsAboutPage::SettingsAboutPage(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace6());

    // ── 头部：图标 + 名称 + 版本 + 操作按钮 ──
    auto *headerRow = new QHBoxLayout();
    headerRow->setSpacing(theme::kSpace4());
    auto *iconLabel = new QLabel(this);
    iconLabel->setPixmap(theme::appIcon().pixmap(64, 64));
    headerRow->addWidget(iconLabel, 0, Qt::AlignTop);

    auto *titleColumn = new QVBoxLayout();
    titleColumn->setSpacing(3);
    auto *nameLabel = new QLabel(QStringLiteral("TATOTERM"), this);
    nameLabel->setObjectName(QStringLiteral("AboutName"));
    titleColumn->addWidget(nameLabel);
    auto *taglineLabel = new QLabel(tr("本地终端与远程运维 · SSH RDP SPICE VNC"), this);
    taglineLabel->setObjectName(QStringLiteral("AboutTagline"));
    titleColumn->addWidget(taglineLabel);
    auto *versionLabel = new QLabel(
        QStringLiteral("%1 · %2 %3").arg(QString::fromLatin1(TATOTERM_VERSION_STR), QSysInfo::kernelType(),
                                          QSysInfo::currentCpuArchitecture()),
        this);
    versionLabel->setProperty("mono", true);
    versionLabel->setProperty("muted", true);
    titleColumn->addWidget(versionLabel);
    headerRow->addLayout(titleColumn, 1);

    auto *actionsColumn = new QVBoxLayout();
    actionsColumn->setSpacing(theme::kSpace2());
    m_checkUpdateButton = new QPushButton(tr("检查更新"), this);
    theme::styleButton(m_checkUpdateButton, theme::ButtonVariant::Primary);
    connect(m_checkUpdateButton, &QPushButton::clicked, this, &SettingsAboutPage::handleCheckUpdate);
    actionsColumn->addWidget(m_checkUpdateButton);
    auto *copyInfoButton = new QPushButton(tr("复制版本信息"), this);
    theme::styleButton(copyInfoButton, theme::ButtonVariant::Secondary);
    connect(copyInfoButton, &QPushButton::clicked, this, &SettingsAboutPage::handleCopyVersionInfo);
    actionsColumn->addWidget(copyInfoButton);
    m_updateStatus = new QLabel(this);
    m_updateStatus->setProperty("mono", true);
    m_updateStatus->setProperty("muted", true);
    m_updateStatus->setWordWrap(true);
    m_updateStatus->setMaximumWidth(220);
    // 预留两行高度并且**一直可见**：否则"已是最新版本（当前版本）"出现时
    // 这一列突然长高，把整页下面的内容往下挤。空文本时也占着这两行。
    m_updateStatus->setMinimumHeight(38);
    m_updateStatus->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_updateStatus->setText(QString());
    actionsColumn->addWidget(m_updateStatus);
    headerRow->addLayout(actionsColumn);

    // 只处理**用户在这里点出来的**那次检查的结果；后台自动检查的结果由左栏
    // 升级图标表达，不在关于页上冒出来。
    UpdateService *service = UpdateService::instance();
    auto finish = [this](const QString &text) {
        m_checkUpdateButton->setEnabled(true);
        m_updateStatus->setText(text);
        m_updateStatus->show();
    };
    connect(service, &UpdateService::upToDate, this, [finish](bool user) {
        if (user)
            finish(tr("已是最新版本（%1）").arg(UpdateService::currentVersion()));
    });
    connect(service, &UpdateService::checkFailed, this, [finish](const QString &message, bool user) {
        if (user)
            finish(tr("检查失败：%1").arg(message));
    });
    connect(service, &UpdateService::updateAvailable, this, [this, finish](const ReleaseInfo &info, bool user) {
        if (!user)
            return;
        finish(tr("发现新版本 %1").arg(info.version));
        // 跟左栏升级图标、消息中心那条入口共用一个单实例窗口：这里也新开一个的话，
        // 用户已经开着升级窗口再点一次“检查更新”就会多出一个（见 UpgradeDialog::present）。
        UpgradeDialog::present(info, this);
    });

    root->addLayout(headerRow);

    // ── 运行时依赖库版本 ──
    auto *runtimeSection = new QVBoxLayout();
    runtimeSection->setSpacing(theme::kSpace2());
    auto *runtimeHeading = new QLabel(tr("运行时"), this);
    theme::styleDynamic(runtimeHeading, [runtimeHeading]() {
        runtimeHeading->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    runtimeSection->addWidget(runtimeHeading);
    auto *runtimeGrid = new QGridLayout();
    runtimeGrid->setHorizontalSpacing(theme::kSpace6());
    runtimeGrid->setVerticalSpacing(5);
    const QVector<QPair<QString, QString>> runtimeRows = {
        {QStringLiteral("Qt"), QString::fromLatin1(QT_VERSION_STR)},
        {QStringLiteral("libssh"), QString::fromLatin1(LIBSSH_VERSION_STR)},
        {QStringLiteral("libvterm"), tr("内置")},
        {QStringLiteral("FreeRDP"), QString::fromLatin1(FREERDP_VERSION_STR)},
        {QStringLiteral("spice-client-glib"), QString::fromLatin1(SPICE_CLIENT_GLIB_VERSION_STR)},
        {QStringLiteral("libvncclient"), QString::fromLatin1(VNCCLIENT_VERSION_STR)},
        {QStringLiteral("qtkeychain"), QString::fromLatin1(QTKEYCHAIN_VERSION_STR)},
    };
    for (int i = 0; i < runtimeRows.size(); ++i) {
        auto *nameLbl = new QLabel(runtimeRows.at(i).first, this);
        theme::styleDynamic(nameLbl, [nameLbl]() {
            nameLbl->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(75))));
        });
        auto *valueLbl = new QLabel(runtimeRows.at(i).second, this);
        valueLbl->setProperty("mono", true);
        runtimeGrid->addWidget(nameLbl, i / 2, (i % 2) * 2);
        runtimeGrid->addWidget(valueLbl, i / 2, (i % 2) * 2 + 1);
    }
    runtimeSection->addLayout(runtimeGrid);
    root->addLayout(runtimeSection);

    // ── 目录 ──
    auto *dirSection = new QVBoxLayout();
    dirSection->setSpacing(theme::kSpace2());
    auto *dirHeading = new QLabel(tr("目录"), this);
    theme::styleDynamic(dirHeading, [dirHeading]() {
        dirHeading->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    dirSection->addWidget(dirHeading);
    auto *dirRows = new QVBoxLayout();
    dirRows->setContentsMargins(0, 0, 0, 0);
    dirRows->setSpacing(0);
    // **不要用 AppConfigLocation**：那个值是 ~/.config/<组织>/<应用>，比配置
    // 文件真正所在的位置多一层——QSettings 用的是 ~/.config/TatoTerm/TatoTerm.conf，
    // 也就是 ~/.config/TatoTerm。直接问 QSettings 自己的文件在哪，取它的目录，
    // 这样不管以后换了格式/作用域都还是对的。
#ifdef Q_OS_WIN
    // Windows 上 QSettings 默认存注册表(NativeFormat)，fileName() 是
    // "\HKEY_CURRENT_USER\Software\TatoTerm\TatoTerm" 这样的注册表路径，不是文件——
    // 照上面取目录会拼出 C:/HKEY_CURRENT_USER/... 这种不存在的路径，"打开"按钮会
    // 建出一串空目录再打开它。直接显示注册表位置，不给打开按钮。
    QString settingsLocation = QSettings().fileName();
    if (settingsLocation.startsWith(QLatin1Char('\\')))
        settingsLocation.remove(0, 1);
    dirRows->addWidget(makeDirectoryRow(this, tr("配置"), tr("注册表 %1").arg(settingsLocation),
                                         /*last=*/false, /*openable=*/false));
#else
    dirRows->addWidget(makeDirectoryRow(this, tr("配置"),
                                         QFileInfo(QSettings().fileName()).absolutePath()));
#endif
    dirRows->addWidget(makeDirectoryRow(
        this, tr("知识库"),
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/knowledgebase")));
    dirRows->addWidget(makeDirectoryRow(this, tr("日志"), logging::logDirectory(), /*last=*/true));
    dirSection->addLayout(dirRows);
    root->addLayout(dirSection);

    root->addStretch(1);

    // ── 底部许可信息 ──
    auto *licenseRow = new QHBoxLayout();
    auto *licenseLabel = new QLabel(QStringLiteral("GPL-3.0"), this);
    theme::styleDynamic(licenseLabel, [licenseLabel]() {
        licenseLabel->setStyleSheet(QStringLiteral("color: %1; font-family: 'IBM Plex Mono', monospace; font-size: 11px;")
                                         .arg(theme::cssRgba(theme::textAlpha(55))));
    });
    licenseRow->addWidget(licenseLabel);
    licenseRow->addStretch(1);
    root->addLayout(licenseRow);
}

void SettingsAboutPage::handleCheckUpdate()
{
    m_checkUpdateButton->setEnabled(false);
    m_updateStatus->setText(tr("正在检查…"));
    m_updateStatus->show();
    UpdateService::instance()->checkNow(true);
}

void SettingsAboutPage::handleCopyVersionInfo()
{
    const QString info = QStringLiteral("TatoTerm %1\n%2 %3\nQt %4\nlibssh %5\nFreeRDP %6\n"
                                         "spice-client-glib %7\nlibvncclient %8\nqtkeychain %9")
                              .arg(QString::fromLatin1(TATOTERM_VERSION_STR), QSysInfo::kernelType(),
                                   QSysInfo::currentCpuArchitecture(), QString::fromLatin1(QT_VERSION_STR),
                                   QString::fromLatin1(LIBSSH_VERSION_STR),
                                   QString::fromLatin1(FREERDP_VERSION_STR),
                                   QString::fromLatin1(SPICE_CLIENT_GLIB_VERSION_STR),
                                   QString::fromLatin1(VNCCLIENT_VERSION_STR),
                                   QString::fromLatin1(QTKEYCHAIN_VERSION_STR));
    QGuiApplication::clipboard()->setText(info);
}
