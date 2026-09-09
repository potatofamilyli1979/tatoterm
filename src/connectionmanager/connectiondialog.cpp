#include "connectionmanager/connectiondialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "style/theme.h"

namespace
{
// 顺序对应 buildUi() 里创建的 5 个协议按钮，QButtonGroup 的 id 就是这个
// 数组的下标。
constexpr ConnectionProtocol kProtocolOrder[] = {ConnectionProtocol::Ssh, ConnectionProtocol::Local,
                                                  ConnectionProtocol::Rdp, ConnectionProtocol::Spice,
                                                  ConnectionProtocol::Vnc};

QString protocolLabel(ConnectionProtocol protocol)
{
    switch (protocol) {
    case ConnectionProtocol::Ssh:
        return QStringLiteral("SSH");
    case ConnectionProtocol::Local:
        return QStringLiteral("本地");
    case ConnectionProtocol::Rdp:
        return QStringLiteral("RDP");
    case ConnectionProtocol::Spice:
        return QStringLiteral("SPICE");
    case ConnectionProtocol::Vnc:
        return QStringLiteral("VNC");
    }
    return QString();
}

QLabel *makeCaption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(
            QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    return label;
}

QWidget *fieldRow(const QString &label, QWidget *input, QWidget *parent)
{
    auto *row = new QWidget(parent);
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    layout->addWidget(makeCaption(label, row));
    layout->addWidget(input);
    return row;
}
} // namespace

ConnectionDialog::ConnectionDialog(ProfileStore *store, CredentialStore *credentials, QWidget *parent)
    : FramelessDialog(parent), m_store(store), m_credentials(credentials)
{
    setWindowTitle(QStringLiteral("新建连接"));
    setFixedWidth(540); // 宽度写死，高度交给布局按内容自动算

    buildUi();
    loadJumpHostChoices();
    loadGroupChoices();
    applyProtocolVisibility();

    // 高度不写死，但也不能没有上限——字段最多的协议(SSH，跳板机/密钥路径/
    // 登录后执行都在)在小分辨率屏幕上实测会比屏幕可用高度还高，底部"保存"/
    // "保存并连接"两个按钮被顶到屏幕外点不到。这里按当前屏幕可用高度的
    // 85% 封顶，配合 buildUi() 里把表单区域包进 QScrollArea(而不是限制
    // 表单本身)，超出的部分在对话框内部滚动，底部按钮所在的 footer 不在
    // 滚动区域内、始终可见。
    QScreen *scr = screen();
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    if (scr)
        setMaximumHeight(qMax(360, static_cast<int>(scr->availableGeometry().height() * 0.85)));
}

void ConnectionDialog::buildUi()
{
    auto *outer = bodyLayout(); // 已经是 0 边距/0 间距，body/footer 各自管自己的内边距

    auto *body = new QWidget(this);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(theme::kSpace4() + 6, theme::kSpace4() + 6, theme::kSpace4() + 6, theme::kSpace4());
    layout->setSpacing(theme::kSpace4());

    // ---- 协议分段控件 ----
    auto *segRow = new QWidget(body);
    auto *segLayout = new QHBoxLayout(segRow);
    segLayout->setContentsMargins(0, 0, 0, 0);
    segLayout->setSpacing(0);
    m_protocolGroup = new QButtonGroup(this);
    m_protocolGroup->setExclusive(true);
    for (int i = 0; i < 5; ++i) {
        auto *btn = new QPushButton(protocolLabel(kProtocolOrder[i]), segRow);
        btn->setCheckable(true);
        btn->setFlat(true);
        btn->setCursor(Qt::PointingHandCursor);
        // 选中态文字颜色是固定的浅色(#f2f2f3)，不是 theme::bg()——选中底是
        // accent 蓝(两套主题同一个值)，要的是"跟这个蓝色形成对比的浅色
        // 文字"，不是"当前主题背景色"，深色模式下 theme::bg() 会变深，
        // 反而对比度不够，跟 quickconnectdialog.cpp 里同款修复是一个道理。
        theme::styleDynamic(btn, [btn]() {
            btn->setStyleSheet(
                QStringLiteral("QPushButton { background: transparent; color: %1; border: 1px solid %2; "
                               "padding: 7px 0; font-size: 13px; }"
                               "QPushButton:checked { background: %3; color: #f2f2f3; border-color: %3; }"
                               "QPushButton:hover:!checked { background: %4; }")
                    .arg(theme::text().name(), theme::cssRgba(theme::dividerColor()), theme::accent().name(),
                         theme::cssRgba(theme::textAlpha(7))));
        });
        m_protocolGroup->addButton(btn, i);
        segLayout->addWidget(btn, 1);
        m_protocolButtons << btn;
    }
    m_protocolButtons[0]->setChecked(true); // 默认 SSH，最常用的协议
    connect(m_protocolGroup, &QButtonGroup::idClicked, this, &ConnectionDialog::applyProtocolVisibility);
    layout->addWidget(segRow);

    // ---- 名称 ----
    m_nameEdit = new QLineEdit(body);
    layout->addWidget(fieldRow(QStringLiteral("名称"), m_nameEdit, body));

    // ---- 主机 + 端口 ----
    m_hostRow = new QWidget(body);
    auto *hostGrid = new QHBoxLayout(m_hostRow);
    hostGrid->setContentsMargins(0, 0, 0, 0);
    hostGrid->setSpacing(theme::kSpace3());
    m_hostEdit = new QLineEdit(m_hostRow);
    m_hostEdit->setFont(theme::monoFont(10));
    m_portEdit = new QLineEdit(m_hostRow);
    m_portEdit->setFont(theme::monoFont(10));
    m_portEdit->setValidator(new QIntValidator(1, 65535, m_portEdit));
    m_portEdit->setFixedWidth(92);
    hostGrid->addWidget(fieldRow(QStringLiteral("主机"), m_hostEdit, m_hostRow), 1);
    hostGrid->addWidget(fieldRow(QStringLiteral("端口"), m_portEdit, m_hostRow));
    layout->addWidget(m_hostRow);

    // ---- 用户名 ----
    m_usernameEdit = new QLineEdit(body);
    m_usernameEdit->setFont(theme::monoFont(10));
    m_usernameRow = fieldRow(QStringLiteral("用户名"), m_usernameEdit, body);
    layout->addWidget(m_usernameRow);

    // ---- 认证方式(仅 SSH) ----
    m_authRow = new QWidget(body);
    auto *authLayout = new QVBoxLayout(m_authRow);
    authLayout->setContentsMargins(0, 0, 0, 0);
    m_authMethodCombo = new QComboBox(m_authRow);
    m_authMethodCombo->addItem(QStringLiteral("私钥文件"), static_cast<int>(SshAuthMethod::PrivateKey));
    m_authMethodCombo->addItem(QStringLiteral("密码"), static_cast<int>(SshAuthMethod::Password));
    connect(m_authMethodCombo, &QComboBox::currentIndexChanged, this, &ConnectionDialog::applyProtocolVisibility);
    authLayout->addWidget(fieldRow(QStringLiteral("认证方式"), m_authMethodCombo, m_authRow));
    layout->addWidget(m_authRow);

    // ---- 私钥路径 ----
    m_privateKeyRow = new QWidget(body);
    auto *keyLayout = new QVBoxLayout(m_privateKeyRow);
    keyLayout->setContentsMargins(0, 0, 0, 0);
    keyLayout->addWidget(makeCaption(QStringLiteral("私钥"), m_privateKeyRow));
    auto *keyInputRow = new QHBoxLayout();
    m_privateKeyEdit = new QLineEdit(m_privateKeyRow);
    m_privateKeyEdit->setFont(theme::monoFont(10));
    m_privateKeyEdit->setPlaceholderText(QStringLiteral("~/.ssh/id_ed25519"));
    keyInputRow->addWidget(m_privateKeyEdit, 1);
    auto *browseButton = new QPushButton(QStringLiteral("浏览"), m_privateKeyRow);
    theme::styleButton(browseButton, theme::ButtonVariant::Secondary);
    connect(browseButton, &QPushButton::clicked, this, &ConnectionDialog::browsePrivateKey);
    keyInputRow->addWidget(browseButton);
    keyLayout->addLayout(keyInputRow);
    layout->addWidget(m_privateKeyRow);

    // ---- 密码(SSH 密码认证 或 RDP/SPICE/VNC) ----
    m_passwordRow = new QWidget(body);
    auto *passwordLayout = new QVBoxLayout(m_passwordRow);
    passwordLayout->setContentsMargins(0, 0, 0, 0);
    passwordLayout->setSpacing(theme::kSpace2());
    m_passwordEdit = new QLineEdit(m_passwordRow);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    passwordLayout->addWidget(fieldRow(QStringLiteral("密码"), m_passwordEdit, m_passwordRow));
    m_savePasswordCheck = new QCheckBox(QStringLiteral("保存到系统密钥链（libsecret / Credential Manager）"),
                                         m_passwordRow);
    m_savePasswordCheck->setChecked(true);
    // 设置页"安全与密钥链 · 保存密码与私钥口令"是全局开关——关掉之后这条
    // 复选框直接锁死不勾，跟单条连接各自的选择无关(全局禁止级别高于单条
    // 连接的偏好)；开着的时候行为跟这个全局开关加进来之前完全一样。
    if (!QSettings().value(QStringLiteral("security/savePasswords"), true).toBool()) {
        m_savePasswordCheck->setChecked(false);
        m_savePasswordCheck->setEnabled(false);
    }
    passwordLayout->addWidget(m_savePasswordCheck);
    // 只有 SSH 密码认证走 sshpass 自动登录这条路(见 sshsession.cpp)，
    // RDP/SPICE/VNC 是直接把密码传给各自协议库，不需要 sshpass，这条提示
    // 只在 SSH 时可能显示(applyProtocolVisibility() 按协议+是否装了
    // sshpass 决定要不要显示)。
    m_sshPasswordHint = makeCaption(
        QStringLiteral("系统未安装 sshpass，保存的密码不会自动填入，仍需手动在终端里输入"), m_passwordRow);
    m_sshPasswordHint->setWordWrap(true);
    passwordLayout->addWidget(m_sshPasswordHint);
    layout->addWidget(m_passwordRow);

    // ---- 跳板机(仅 SSH) ----
    m_jumpHostRow = new QWidget(body);
    auto *jumpLayout = new QVBoxLayout(m_jumpHostRow);
    jumpLayout->setContentsMargins(0, 0, 0, 0);
    m_jumpHostCombo = new QComboBox(m_jumpHostRow);
    jumpLayout->addWidget(fieldRow(QStringLiteral("跳板机"), m_jumpHostCombo, m_jumpHostRow));
    layout->addWidget(m_jumpHostRow);

    // ---- 分组 ----
    m_groupCombo = new QComboBox(body);
    m_groupCombo->setEditable(true);
    m_groupCombo->setInsertPolicy(QComboBox::NoInsert); // 新分组名字在 trySave() 里手动建，不靠 QComboBox 自动插入
    layout->addWidget(fieldRow(QStringLiteral("分组（可直接输入新名字）"), m_groupCombo, body));

    // ---- 标签 ----
    m_tagsEdit = new QLineEdit(body);
    m_tagsEdit->setPlaceholderText(QStringLiteral("空格分隔，例如 k8s gpu idc-bj"));
    layout->addWidget(fieldRow(QStringLiteral("标签"), m_tagsEdit, body));

    // ---- 登录后执行(SSH/本地) ----
    m_loginCommandRow = new QWidget(body);
    auto *loginCmdLayout = new QVBoxLayout(m_loginCommandRow);
    loginCmdLayout->setContentsMargins(0, 0, 0, 0);
    m_loginCommandEdit = new QLineEdit(m_loginCommandRow);
    m_loginCommandEdit->setFont(theme::monoFont(10));
    m_loginCommandEdit->setPlaceholderText(QStringLiteral("tmux attach || tmux new"));
    loginCmdLayout->addWidget(fieldRow(QStringLiteral("登录后执行"), m_loginCommandEdit, m_loginCommandRow));
    layout->addWidget(m_loginCommandRow);

    // ---- 收藏 ----
    m_favoriteCheck = new QCheckBox(QStringLiteral("收藏"), body);
    layout->addWidget(m_favoriteCheck);

    layout->addStretch(1);

    // 表单区域包一层可滚动容器——见构造函数里 setMaximumHeight() 那段的
    // 注释，字段多的协议(尤其 SSH)内容高度可能超出屏幕，靠这个滚动而不是
    // 让整个对话框(以及底部按钮)被顶到屏幕外。footer 留在滚动区域之外，
    // 始终可见。
    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setWidget(body);
    outer->addWidget(scrollArea, 1);

    // ---- 底部按钮 ----
    auto *footer = new QWidget(this);
    footer->setAttribute(Qt::WA_StyledBackground, true);
    // #objectName 精确选择器——裸属性会污染 footer 里的按钮子控件，见
    // detailpanel.cpp header 处同类问题的注释。
    footer->setObjectName(QStringLiteral("connectionDialogFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    footerLayout->setSpacing(theme::kSpace2());

    auto *cancelButton = new QPushButton(QStringLiteral("取消"), footer);
    theme::styleButton(cancelButton, theme::ButtonVariant::Ghost);
    connect(cancelButton, &QPushButton::clicked, this, &ConnectionDialog::reject);
    footerLayout->addWidget(cancelButton);
    footerLayout->addStretch(1);

    auto *saveButton = new QPushButton(QStringLiteral("保存"), footer);
    theme::styleButton(saveButton, theme::ButtonVariant::Secondary);
    connect(saveButton, &QPushButton::clicked, this, [this]() {
        if (trySave(false))
            accept();
    });
    footerLayout->addWidget(saveButton);

    auto *saveAndConnectButton = new QPushButton(QStringLiteral("保存并连接"), footer);
    theme::styleButton(saveAndConnectButton, theme::ButtonVariant::Primary);
    connect(saveAndConnectButton, &QPushButton::clicked, this, [this]() {
        if (trySave(true))
            accept();
    });
    footerLayout->addWidget(saveAndConnectButton);

    outer->addWidget(footer);
}

ConnectionProtocol ConnectionDialog::selectedProtocol() const
{
    const int id = m_protocolGroup->checkedId();
    if (id < 0 || id >= 5)
        return ConnectionProtocol::Ssh;
    return kProtocolOrder[id];
}

void ConnectionDialog::applyProtocolVisibility()
{
    const ConnectionProtocol proto = selectedProtocol();
    const bool isLocal = proto == ConnectionProtocol::Local;
    const bool isSsh = proto == ConnectionProtocol::Ssh;
    const bool isPasswordOnlyProtocol =
        proto == ConnectionProtocol::Rdp || proto == ConnectionProtocol::Spice || proto == ConnectionProtocol::Vnc;

    m_hostRow->setVisible(!isLocal);
    // 用户名 SSH 和 RDP 都真正会用到——RDP 是 Windows 登录，天然需要账号
    // (支持"DOMAIN\用户名"写法，见 RdpSession::startConnect() 的解析)。
    // SPICE/VNC 的标准 ticket/RFB 认证不需要用户名，显示出来会让人误以为
    // 填了就生效，参见 docs/ARCHITECTURE.md 里 SPICE/VNC 认证方式的说明，
    // 这两种协议继续隐藏。
    const bool isRdp = proto == ConnectionProtocol::Rdp;
    m_usernameRow->setVisible(isSsh || isRdp);
    m_authRow->setVisible(isSsh);

    const bool sshWantsPrivateKey =
        isSsh && m_authMethodCombo->currentData().toInt() == static_cast<int>(SshAuthMethod::PrivateKey);
    m_privateKeyRow->setVisible(sshWantsPrivateKey);
    m_passwordRow->setVisible(isPasswordOnlyProtocol || (isSsh && !sshWantsPrivateKey));
    // 只在 SSH 密码认证 + 系统没装 sshpass 时提示——RDP/SPICE/VNC 不需要
    // sshpass(直接传密码给协议库)，装了 sshpass 就不用提醒，见
    // sshsession.cpp/credentialstore.h 的注释。QStandardPaths::findExecutable()
    // 每次都现查，不缓存——这是设置页之外唯一会用到这个判断的地方，装/卸
    // sshpass 不频繁，没必要为这一次性判断加缓存。
    m_sshPasswordHint->setVisible(isSsh && !sshWantsPrivateKey &&
                                   QStandardPaths::findExecutable(QStringLiteral("sshpass")).isEmpty());
    m_jumpHostRow->setVisible(isSsh);
    m_loginCommandRow->setVisible(isSsh || isLocal);
}

void ConnectionDialog::loadJumpHostChoices()
{
    m_jumpHostCombo->clear();
    m_jumpHostCombo->addItem(QStringLiteral("不经跳板机"), 0);
    for (const ConnectionProfile &p : m_store->listProfiles()) {
        if (p.protocol != ConnectionProtocol::Ssh || p.id == m_editing.id)
            continue; // 不能把自己设成自己的跳板机
        m_jumpHostCombo->addItem(p.name, p.id);
    }
}

void ConnectionDialog::loadGroupChoices()
{
    m_groupCombo->clear();
    m_groupCombo->addItem(QString(), 0); // 未分组
    for (const ConnectionGroup &g : m_store->listGroups())
        m_groupCombo->addItem(g.name, g.id);
}

void ConnectionDialog::browsePrivateKey()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择私钥文件"),
                                                        QDir::homePath() + QStringLiteral("/.ssh"));
    if (!path.isEmpty())
        m_privateKeyEdit->setText(path);
}

void ConnectionDialog::setEditingProfile(const ConnectionProfile &profile)
{
    m_editing = profile;
    setWindowTitle(QStringLiteral("编辑连接"));
    loadJumpHostChoices(); // 排除掉自己
    fillFromProfile(profile);
}

void ConnectionDialog::fillFromProfile(const ConnectionProfile &profile)
{
    for (int i = 0; i < 5; ++i) {
        if (kProtocolOrder[i] == profile.protocol) {
            m_protocolButtons[i]->setChecked(true);
            break;
        }
    }
    m_nameEdit->setText(profile.name);
    m_hostEdit->setText(profile.host);
    m_portEdit->setText(profile.port != 0 ? QString::number(profile.port) : QString());
    m_usernameEdit->setText(profile.username);
    m_authMethodCombo->setCurrentIndex(profile.authMethod == SshAuthMethod::Password ? 1 : 0);
    m_privateKeyEdit->setText(profile.privateKeyPath);
    m_savePasswordCheck->setChecked(!profile.credentialRef.isEmpty());
    const int jumpIndex = m_jumpHostCombo->findData(profile.jumpHostId);
    m_jumpHostCombo->setCurrentIndex(jumpIndex >= 0 ? jumpIndex : 0);
    const int groupIndex = m_groupCombo->findData(profile.groupId);
    m_groupCombo->setCurrentIndex(groupIndex >= 0 ? groupIndex : 0);
    m_tagsEdit->setText(profile.tags.join(QStringLiteral(" ")));
    m_favoriteCheck->setChecked(profile.favorite);
    m_loginCommandEdit->setText(profile.loginCommand);
    applyProtocolVisibility();
}

bool ConnectionDialog::trySave(bool alsoConnect)
{
    const ConnectionProtocol protocol = selectedProtocol();

    if (m_nameEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("新建连接"), QStringLiteral("请填写名称。"));
        return false;
    }
    if (protocol != ConnectionProtocol::Local && m_hostEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("新建连接"), QStringLiteral("请填写主机地址。"));
        return false;
    }

    ConnectionProfile profile = m_editing; // 保留 id(0 表示新建)/createdAt 等由 ProfileStore 处理的字段
    profile.name = m_nameEdit->text().trimmed();
    profile.protocol = protocol;
    profile.host = protocol == ConnectionProtocol::Local ? QString() : m_hostEdit->text().trimmed();
    profile.port = static_cast<quint16>(m_portEdit->text().toUInt());
    profile.username = m_usernameEdit->text().trimmed();
    profile.authMethod = static_cast<SshAuthMethod>(m_authMethodCombo->currentData().toInt());
    profile.privateKeyPath = m_privateKeyRow->isVisible() ? m_privateKeyEdit->text().trimmed() : QString();
    profile.jumpHostId = protocol == ConnectionProtocol::Ssh ? m_jumpHostCombo->currentData().toLongLong() : 0;
    profile.groupId = m_groupCombo->currentData().toLongLong();
    if (profile.groupId == 0 && !m_groupCombo->currentText().trimmed().isEmpty()) {
        // 输入框里的文字在候选列表里找不到对应项——当作要新建一个分组。
        profile.groupId = m_store->addGroup(m_groupCombo->currentText().trimmed());
    }
    profile.tags = m_tagsEdit->text().split(QChar(' '), Qt::SkipEmptyParts);
    profile.favorite = m_favoriteCheck->isChecked();
    profile.loginCommand = m_loginCommandRow->isVisible() ? m_loginCommandEdit->text().trimmed() : QString();

    // 密码：只有"密码行可见 + 用户勾了保存 + 确实输入了新密码"才写密钥链；
    // 编辑已有连接、密码框留空时保留原来的 credentialRef 不动(用户没打算
    // 改密码)。全局开关(security/savePasswords)在这里再判一次而不是只在
    // 构造函数里禁用复选框——fillFromProfile() 编辑已有连接时会按
    // profile.credentialRef 是否非空重新勾选这个框，只靠"禁用控件"挡不住
    // 这条回写路径，必须在真正落盘前也拦一遍。
    const bool savePasswordsAllowed = QSettings().value(QStringLiteral("security/savePasswords"), true).toBool();
    if (savePasswordsAllowed && m_passwordRow->isVisible() && m_savePasswordCheck->isChecked() &&
        !m_passwordEdit->text().isEmpty()) {
        if (profile.credentialRef.isEmpty())
            profile.credentialRef = CredentialStore::newCredentialRef();
        // 异步写系统密钥链，不阻塞对话框关闭——本地 D-Bus 调用通常几毫秒
        // 就完成，真正去"连接"这个 profile 是用户后续的操作，早就写完了。
        m_credentials->store(profile.credentialRef, m_passwordEdit->text(), [](bool ok, QString err) {
            if (!ok)
                qWarning() << "[tatoterm] 密码写入系统密钥链失败:" << err;
        });
    } else if (!m_passwordRow->isVisible()) {
        profile.credentialRef.clear();
    }

    if (profile.id == 0) {
        const qint64 id = m_store->addProfile(profile);
        if (id == 0) {
            QMessageBox::warning(this, QStringLiteral("新建连接"),
                                  QStringLiteral("保存失败：%1").arg(m_store->errorString()));
            return false;
        }
        profile.id = id;
    } else if (!m_store->updateProfile(profile)) {
        QMessageBox::warning(this, QStringLiteral("编辑连接"),
                              QStringLiteral("保存失败：%1").arg(m_store->errorString()));
        return false;
    }

    m_savedProfile = profile;
    m_connectAfterSave = alsoConnect;
    return true;
}
