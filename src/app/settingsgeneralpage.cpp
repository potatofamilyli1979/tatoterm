#include "app/settingsgeneralpage.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTextStream>
#include <QVBoxLayout>

#include "app/settingsswitch.h"
#include "app/settingswidgets.h"
#include "core/translator.h"
#include "style/theme.h"
#include "update/updateservice.h"

namespace
{
QString autostartFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
        QStringLiteral("/autostart/tatoterm.desktop");
}

// 内容照抄 assets/tatoterm.desktop 加一行 X-GNOME-Autostart-enabled=true——
// 后者不是标准 XDG autostart 规范要求的字段，但 GNOME/大多数桌面环境认这个
// 键管"用户在设置里临时关掉了这个自启动项"，写上更保险(哪怕当前桌面环境
// 不认，也无害)。
bool writeAutostartFile()
{
    const QString path = autostartFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    QTextStream out(&file);
    out << "[Desktop Entry]\n"
           "Type=Application\n"
           "Version=1.0\n"
           "Name=TatoTerm\n"
           "Comment=终端与远程桌面客户端\n"
           "Exec=tatoterm\n"
           "Icon=tatoterm\n"
           "Terminal=false\n"
           "Categories=Utility;TerminalEmulator;RemoteAccess;\n"
           "StartupWMClass=tatoterm\n"
           "X-GNOME-Autostart-enabled=true\n";
    return true;
}

bool removeAutostartFile()
{
    QFile file(autostartFilePath());
    return !file.exists() || file.remove();
}
} // namespace

// 这一页所有 QSettings key 用 "app/" 前缀，不是 "general/"——踩过一次真实
// 的坑，用独立小程序隔离验证过：QSettings 的 IniFormat 对字面量恰好是
// "general"(大小写不敏感)的顶层组名有历史遗留的特殊处理，写入时会转成
// 文件里的 "[%General]"；但从磁盘重新解析这个文件之后，组名在内部变成
// "General"(首字母大写)，这时候用代码里原样写的小写 "general/xxx" 去查，
// 会查不到——只有同一个 QSettings 对象自己"刚写完立刻读"能命中(那时候查的
// 是还没落盘的内存态)，换一个新对象/新进程重新从磁盘解析后就查不到了，
// 表现成"这一页的开关每次重启都看起来没保存"，其实每次都真的写盘成功了，
// 单纯是读的时候 key 对不上。改成 "app/" 前缀，从磁盘重新解析后组名恰好
// 还是 "app"(不在 Qt 那张特殊表里)，读写用的字符串完全一致，不存在这个
// 陷阱。
SettingsGeneralPage::SettingsGeneralPage(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace6());

    QSettings settings;

    // ── 启动 ──
    auto *startupSection = new QVBoxLayout();
    startupSection->setSpacing(theme::kSpace2());
    startupSection->addWidget(settingswidgets::makeSectionHeading(this, tr("启动")));
    auto *startupRows = new QVBoxLayout();
    startupRows->setContentsMargins(0, 0, 0, 0);
    startupRows->setSpacing(0);

    m_autostartSwitch = new SettingsSwitch(this);
    // 文件是否存在才是真正的事实来源(没有任何代码会去读 general/autostart
    // 这个 QSettings key——之前在这里把磁盘状态又写回 QSettings 纯属多余的
    // 镜像，且每次打开设置页的"通用"分页都要重复写一次；这个多余的写入被
    // 怀疑是设置文件里出现重复 [%General] 节的根因——用一个跟其它设置页
    // 完全独立、生命周期很短的 QSettings 对象在几乎每次打开设置窗口时都去
    // 写同一个 group，容易跟同一时间别的分页/回调各自开的 QSettings 对象
    // 互相踩，见 docs/ARCHITECTURE.md 这一条的记录)。这里只按磁盘状态初始化
    // 开关的勾选状态，不再写回 QSettings。
    m_autostartSwitch->setChecked(QFile::exists(autostartFilePath()));
    connect(m_autostartSwitch, &SettingsSwitch::toggled, this, &SettingsGeneralPage::applyAutostart);
    startupRows->addWidget(settingswidgets::makeSettingsRow(this, tr("开机自动启动"),
                                                              tr("登录后驻留托盘，不打开窗口"),
                                                              m_autostartSwitch));

    auto *restoreSessionSwitch = new SettingsSwitch(this);
    restoreSessionSwitch->setChecked(settings.value(QStringLiteral("app/restoreLastSession"), false).toBool());
    connect(restoreSessionSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("app/restoreLastSession"), checked);
    });
    startupRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("启动时恢复上次会话"), tr("仅本地终端与 SSH，远程桌面不自动重连"),
        restoreSessionSwitch));

    const QString defaultNewTab = settings.value(QStringLiteral("app/defaultNewTab"), QStringLiteral("local"))
                                       .toString();
    auto *defaultNewTabSeg = settingswidgets::makeSegmented(
        this, {tr("本地终端"), tr("上次连接")},
        defaultNewTab == QStringLiteral("lastConnection") ? 1 : 0, [](int index) {
            QSettings s;
            s.setValue(QStringLiteral("app/defaultNewTab"),
                       index == 1 ? QStringLiteral("lastConnection") : QStringLiteral("local"));
        });
    auto *defaultNewTabRow = settingswidgets::makeSettingsRow(
        this, tr("默认新建"), tr("Ctrl+⇧+T 建的 tab 用哪种"), defaultNewTabSeg);
    settingswidgets::markLastRow(defaultNewTabRow);
    startupRows->addWidget(defaultNewTabRow);

    startupSection->addLayout(startupRows);
    root->addLayout(startupSection);

    // ── 托盘与窗口 ──
    auto *trayws = new QVBoxLayout();
    trayws->setSpacing(theme::kSpace2());
    trayws->addWidget(settingswidgets::makeSectionHeading(this, tr("托盘与窗口")));
    auto *trayRows = new QVBoxLayout();
    trayRows->setContentsMargins(0, 0, 0, 0);
    trayRows->setSpacing(0);

    auto *trayClickCombo = new QComboBox(this);
    trayClickCombo->addItem(tr("打开连接管理器"), QStringLiteral("openManager"));
    trayClickCombo->addItem(tr("新建本地终端"), QStringLiteral("newTerminal"));
    const QString savedTrayClick =
        settings.value(QStringLiteral("app/trayLeftClick"), QStringLiteral("openManager")).toString();
    const int trayClickIndex = trayClickCombo->findData(savedTrayClick);
    trayClickCombo->setCurrentIndex(trayClickIndex >= 0 ? trayClickIndex : 0);
    connect(trayClickCombo, &QComboBox::currentIndexChanged, this, [trayClickCombo](int index) {
        QSettings s;
        s.setValue(QStringLiteral("app/trayLeftClick"), trayClickCombo->itemData(index).toString());
    });
    trayRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("托盘左键单击"), tr("有窗口时一律激活置前，此项只管无窗口的情形"),
        trayClickCombo));

    const QString closeAction =
        settings.value(QStringLiteral("app/closeWindowAction"), QStringLiteral("minimize")).toString();
    auto *closeActionSeg = settingswidgets::makeSegmented(
        this, {tr("最小化到托盘"), tr("退出程序")},
        closeAction == QStringLiteral("quit") ? 1 : 0, [](int index) {
            QSettings s;
            s.setValue(QStringLiteral("app/closeWindowAction"),
                       index == 1 ? QStringLiteral("quit") : QStringLiteral("minimize"));
        });
    trayRows->addWidget(settingswidgets::makeSettingsRow(this, tr("关闭窗口时"), QString(), closeActionSeg));

    auto *confirmCloseSwitch = new SettingsSwitch(this);
    // 默认 true：这是 SessionWindow::closeEvent() 里此前一直无条件执行的
    // 行为(逐条勾选清单)，默认值必须跟"没有这个开关之前"的实际行为一致，
    // 不能悄悄改变老用户的既有体验。
    confirmCloseSwitch->setChecked(
        settings.value(QStringLiteral("app/confirmCloseWithSessions"), true).toBool());
    connect(confirmCloseSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("app/confirmCloseWithSessions"), checked);
    });
    auto *confirmCloseRow = settingswidgets::makeSettingsRow(
        this, tr("关闭有活动会话的窗口前确认"),
        tr("列出清单逐条勾选，勾掉的转后台保持"), confirmCloseSwitch);
    settingswidgets::markLastRow(confirmCloseRow);
    trayRows->addWidget(confirmCloseRow);

    trayws->addLayout(trayRows);
    root->addLayout(trayws);

    // ── 语言与更新 ──
    auto *langSection = new QVBoxLayout();
    langSection->setSpacing(theme::kSpace2());
    langSection->addWidget(settingswidgets::makeSectionHeading(this, tr("语言与更新")));
    auto *langRows = new QVBoxLayout();
    langRows->setContentsMargins(0, 0, 0, 0);
    langRows->setSpacing(0);

    // 界面语言。装翻译器是启动时的一次性动作（见 core/translator.h），这里只负责
    // 把选择存下来 + 提示"改完要重启"，下面紧跟一行共用的"立即重启应用"。
    // 列表里三项各自用**该语言自己的说法**（简体中文/繁體中文/English）：界面已经
    // 是英文的用户也得能一眼找到自己那一项，只有"跟随系统"跟着当前界面语言翻译。
    auto *langCombo = new QComboBox(this);
    const QVector<translator::Language> languages = translator::availableLanguages();
    const QString currentLanguage = translator::languageCode();
    for (int i = 0; i < languages.size(); ++i) {
        langCombo->addItem(languages.at(i).nativeName, languages.at(i).code);
        if (languages.at(i).code == currentLanguage)
            langCombo->setCurrentIndex(i);
    }
    connect(langCombo, &QComboBox::currentIndexChanged, this, [langCombo](int index) {
        translator::setLanguageCode(langCombo->itemData(index).toString());
    });
    langRows->addWidget(
        settingswidgets::makeSettingsRow(this, tr("界面语言"), tr("改动后需重启应用"), langCombo));
    langRows->addWidget(
        settingswidgets::makeRestartRow(this, tr("界面语言改完不会立刻生效，需要重启应用")));

    // 真实接生效——启动后查一次、之后每隔几小时查一次，见 UpdateService。
    auto *autoUpdateSwitch = new SettingsSwitch(this);
    autoUpdateSwitch->setChecked(UpdateService::instance()->autoCheckEnabled());
    connect(autoUpdateSwitch, &SettingsSwitch::toggled, UpdateService::instance(),
            &UpdateService::setAutoCheckEnabled);
    langRows->addWidget(settingswidgets::makeSettingsRow(this, QStringLiteral("自动检查更新"), QString(),
                                                           autoUpdateSwitch));

    // 更新渠道。测试版渠道也会收到稳定版（两条线上谁新给谁），见
    // server/releases/api.py。
    auto *channelSeg = settingswidgets::makeSegmented(
        this, {tr("稳定版"), tr("测试版")},
        UpdateService::instance()->channel() == QStringLiteral("beta") ? 1 : 0, [](int index) {
            UpdateService::instance()->setChannel(index == 1 ? QStringLiteral("beta") : QStringLiteral("stable"));
        });
    langRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("更新渠道"), tr("测试版能提前拿到新功能，也可能不够稳定"), channelSeg));

    auto *skippedClearButton = new QPushButton(tr("清除"), this);
    theme::styleButton(skippedClearButton, theme::ButtonVariant::Secondary);
    // 跳过的版本由升级窗口的"跳过此版本"写入（经 UpdateService），这里只负责
    // 读出来展示 + 清空。
    const QString skippedVersion = UpdateService::instance()->skippedVersion();
    skippedClearButton->setEnabled(!skippedVersion.isEmpty());
    auto *skippedRow = settingswidgets::makeSettingsRow(
        this, tr("已跳过的版本"),
        skippedVersion.isEmpty() ? QString() : tr("当前跳过：%1").arg(skippedVersion),
        skippedClearButton);
    connect(skippedClearButton, &QPushButton::clicked, this, [skippedClearButton, skippedRow]() {
        // 走 UpdateService：清掉之后它会重新查一次，被跳过的那个版本会重新提示
        UpdateService::instance()->clearSkippedVersion();
        skippedClearButton->setEnabled(false);
        if (auto *hint = skippedRow->findChild<QLabel *>(QStringLiteral("RowHint")))
            hint->setText(QString());
    });
    settingswidgets::markLastRow(skippedRow);
    langRows->addWidget(skippedRow);

    langSection->addLayout(langRows);
    root->addLayout(langSection);

    root->addStretch(1);
}

void SettingsGeneralPage::applyAutostart(bool enabled)
{
    const bool ok = enabled ? writeAutostartFile() : removeAutostartFile();
    if (!ok) {
        // 写/删失败(权限问题等)——把开关退回到磁盘实际状态，不假装成功。
        refreshAutostartFromDisk();
    }
    // 没有 else 分支写 general/autostart 到 QSettings——那个 key 没有任何
    // 代码读，见构造函数里同一处改动的注释；成功时开关本身已经是正确的
    // 勾选状态，不需要再镜像一份。
}

void SettingsGeneralPage::refreshAutostartFromDisk()
{
    const bool exists = QFile::exists(autostartFilePath());
    QSignalBlocker blocker(m_autostartSwitch);
    m_autostartSwitch->setChecked(exists);
}
