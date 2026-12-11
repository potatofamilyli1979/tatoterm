#include "connectionmanager/connectiondialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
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
#include <QVBoxLayout>

#include "connectionmanager/sshtestdialog.h"
#include "connectionmanager/tunnelrulesdialog.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/proxyconfig.h"
#include "ssh/sshjumpauth.h"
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
        return QCoreApplication::translate("ConnectionDialog", "本地");
    case ConnectionProtocol::Rdp:
        return QStringLiteral("RDP");
    case ConnectionProtocol::Spice:
        return QStringLiteral("SPICE");
    case ConnectionProtocol::Vnc:
        return QStringLiteral("VNC");
    }
    return QString();
}

quint16 defaultPortForProtocol(ConnectionProtocol protocol)
{
    switch (protocol) {
    case ConnectionProtocol::Ssh: return 22;
    case ConnectionProtocol::Rdp: return 3389;
    case ConnectionProtocol::Spice:
    case ConnectionProtocol::Vnc: return 5900;
    case ConnectionProtocol::Local: return 0;
    }
    return 0;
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
    setWindowTitle(tr("新建连接"));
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
        // 反而对比度不够，跟 commandpalette.cpp 里同款修复是一个道理。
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
    layout->addWidget(fieldRow(tr("名称"), m_nameEdit, body));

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
    // 新建连接默认 SSH，端口直接显示 22；切到 RDP/SPICE/VNC 时在
    // applyProtocolVisibility() 里按协议换成对应默认端口。
    m_portEdit->setText(QString::number(defaultPortForProtocol(ConnectionProtocol::Ssh)));
    hostGrid->addWidget(fieldRow(tr("主机"), m_hostEdit, m_hostRow), 1);
    hostGrid->addWidget(fieldRow(tr("端口"), m_portEdit, m_hostRow));
    layout->addWidget(m_hostRow);

    // ---- 用户名 ----
    m_usernameEdit = new QLineEdit(body);
    m_usernameEdit->setFont(theme::monoFont(10));
    m_usernameRow = fieldRow(tr("用户名"), m_usernameEdit, body);
    layout->addWidget(m_usernameRow);

    // ---- 认证方式(仅 SSH) ----
    m_authRow = new QWidget(body);
    auto *authLayout = new QVBoxLayout(m_authRow);
    authLayout->setContentsMargins(0, 0, 0, 0);
    m_authMethodCombo = new QComboBox(m_authRow);
    m_authMethodCombo->addItem(tr("私钥文件"), static_cast<int>(SshAuthMethod::PrivateKey));
    m_authMethodCombo->addItem(tr("密码"), static_cast<int>(SshAuthMethod::Password));
    connect(m_authMethodCombo, &QComboBox::currentIndexChanged, this, &ConnectionDialog::applyProtocolVisibility);
    authLayout->addWidget(fieldRow(tr("认证方式"), m_authMethodCombo, m_authRow));
    layout->addWidget(m_authRow);

    // ---- 私钥路径 ----
    m_privateKeyRow = new QWidget(body);
    auto *keyLayout = new QVBoxLayout(m_privateKeyRow);
    keyLayout->setContentsMargins(0, 0, 0, 0);
    keyLayout->addWidget(makeCaption(tr("私钥"), m_privateKeyRow));
    auto *keyInputRow = new QHBoxLayout();
    m_privateKeyEdit = new QLineEdit(m_privateKeyRow);
    m_privateKeyEdit->setFont(theme::monoFont(10));
    m_privateKeyEdit->setPlaceholderText(QStringLiteral("~/.ssh/id_ed25519"));
    keyInputRow->addWidget(m_privateKeyEdit, 1);
    auto *browseButton = new QPushButton(tr("浏览"), m_privateKeyRow);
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
    passwordLayout->addWidget(fieldRow(tr("密码"), m_passwordEdit, m_passwordRow));
    m_savePasswordCheck = new QCheckBox(tr("保存到系统密钥链（libsecret / Credential Manager）"),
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
    layout->addWidget(m_passwordRow);

    // ---- 跳板机(仅 SSH) ----
    m_jumpHostRow = new QWidget(body);
    auto *jumpLayout = new QVBoxLayout(m_jumpHostRow);
    jumpLayout->setContentsMargins(0, 0, 0, 0);
    m_jumpHostCombo = new QComboBox(m_jumpHostRow);
    connect(m_jumpHostCombo, &QComboBox::currentIndexChanged, this,
            &ConnectionDialog::applyProxyJumpExclusivity);
    jumpLayout->addWidget(fieldRow(tr("跳板机"), m_jumpHostCombo, m_jumpHostRow));
    layout->addWidget(m_jumpHostRow);

    // ---- 代理(仅 SSH；与跳板机二选一) ----
    m_proxyRow = new QWidget(body);
    auto *proxyLayout = new QVBoxLayout(m_proxyRow);
    proxyLayout->setContentsMargins(0, 0, 0, 0);
    proxyLayout->setSpacing(theme::kSpace2());
    m_proxyTypeCombo = new QComboBox(m_proxyRow);
    m_proxyTypeCombo->addItem(tr("不使用代理"), static_cast<int>(ProxyType::None));
    m_proxyTypeCombo->addItem(QStringLiteral("SOCKS5"), static_cast<int>(ProxyType::Socks5));
    m_proxyTypeCombo->addItem(QStringLiteral("HTTP"), static_cast<int>(ProxyType::Http));
    connect(m_proxyTypeCombo, &QComboBox::currentIndexChanged, this,
            &ConnectionDialog::applyProxyJumpExclusivity);
    proxyLayout->addWidget(fieldRow(tr("代理"), m_proxyTypeCombo, m_proxyRow));
    // 为什么要二选一：libssh 的 SSH_OPTIONS_FD 只能替掉"连目标那一跳"的
    // socket，它内部的 ProxyJump 是自己另开连接、不经过我们的代理。与其做成
    // "跳板机自己直连、后面的目标走代理"这种半生效的语义，不如在界面上就
    // 锁住，见 ssh/sshworker.cpp 的 doConnect()。
    auto *proxyHint = makeCaption(
        tr("目标服务器在境外、直连很慢或连不上时用代理；只有这条连接走代理，"
           "不影响本机其它程序。SSH 的代理与跳板机二选一。"),
        m_proxyRow);
    proxyHint->setWordWrap(true);
    proxyLayout->addWidget(proxyHint);
    m_proxyHintSpice = makeCaption(
        tr("SPICE 只支持 HTTP 代理，且代理用户名/密码不能包含 @ : / ? # 或空格。"), m_proxyRow);
    m_proxyHintSpice->setWordWrap(true);
    proxyLayout->addWidget(m_proxyHintSpice);
    layout->addWidget(m_proxyRow);

    m_proxyHostRow = new QWidget(body);
    auto *proxyHostGrid = new QHBoxLayout(m_proxyHostRow);
    proxyHostGrid->setContentsMargins(0, 0, 0, 0);
    proxyHostGrid->setSpacing(theme::kSpace3());
    m_proxyHostEdit = new QLineEdit(m_proxyHostRow);
    m_proxyHostEdit->setFont(theme::monoFont(10));
    m_proxyPortEdit = new QLineEdit(m_proxyHostRow);
    m_proxyPortEdit->setFont(theme::monoFont(10));
    m_proxyPortEdit->setValidator(new QIntValidator(1, 65535, m_proxyPortEdit));
    m_proxyPortEdit->setFixedWidth(92);
    proxyHostGrid->addWidget(fieldRow(tr("代理主机"), m_proxyHostEdit, m_proxyHostRow), 1);
    proxyHostGrid->addWidget(fieldRow(tr("端口"), m_proxyPortEdit, m_proxyHostRow));
    layout->addWidget(m_proxyHostRow);

    m_proxyAuthRow = new QWidget(body);
    auto *proxyAuthLayout = new QVBoxLayout(m_proxyAuthRow);
    proxyAuthLayout->setContentsMargins(0, 0, 0, 0);
    proxyAuthLayout->setSpacing(theme::kSpace2());
    m_proxyUsernameEdit = new QLineEdit(m_proxyAuthRow);
    m_proxyUsernameEdit->setFont(theme::monoFont(10));
    proxyAuthLayout->addWidget(fieldRow(tr("代理用户名"), m_proxyUsernameEdit, m_proxyAuthRow));
    m_proxyPasswordEdit = new QLineEdit(m_proxyAuthRow);
    m_proxyPasswordEdit->setEchoMode(QLineEdit::Password);
    // 编辑已有连接时密码框总是空的，底下这行提示交代清楚，跟主密码框不同
    // ——代理密码是后加的功能，老连接里肯定没有，不写一句很容易让人以为
    // "已经保存过了所以不显示"。
    m_proxyPasswordEdit->setPlaceholderText(tr("留空则沿用已保存的密码"));
    proxyAuthLayout->addWidget(fieldRow(tr("代理密码"), m_proxyPasswordEdit, m_proxyAuthRow));
    m_saveProxyPasswordCheck = new QCheckBox(tr("保存代理密码到系统密钥链"), m_proxyAuthRow);
    m_saveProxyPasswordCheck->setChecked(true);
    // 跟主密码那个复选框一样受全局开关管（设置页"安全与密钥链"）。
    if (!QSettings().value(QStringLiteral("security/savePasswords"), true).toBool()) {
        m_saveProxyPasswordCheck->setChecked(false);
        m_saveProxyPasswordCheck->setEnabled(false);
    }
    proxyAuthLayout->addWidget(m_saveProxyPasswordCheck);
    layout->addWidget(m_proxyAuthRow);

    // ---- 端口转发规则（仅 SSH）----
    // 跟运行时的「隧道」弹窗分开：这里编辑的是保存进连接的配置，连上就
    // 自动启动；会话里临时加的规则不写回这里。
    m_tunnelRow = new QWidget(body);
    auto *tunnelLayout = new QVBoxLayout(m_tunnelRow);
    tunnelLayout->setContentsMargins(0, 0, 0, 0);
    tunnelLayout->setSpacing(5);
    tunnelLayout->addWidget(makeCaption(tr("端口转发规则"), m_tunnelRow));
    auto *tunnelLine = new QHBoxLayout;
    m_tunnelSummary = makeCaption(tr("没有保存规则"), m_tunnelRow);
    m_tunnelSummary->setWordWrap(true);
    tunnelLine->addWidget(m_tunnelSummary, 1);
    m_tunnelButton = new QPushButton(tr("编辑规则…"), m_tunnelRow);
    theme::styleButton(m_tunnelButton, theme::ButtonVariant::Ghost);
    tunnelLine->addWidget(m_tunnelButton);
    tunnelLayout->addLayout(tunnelLine);
    auto *tunnelHint = makeCaption(tr("连上这条连接时自动启动；本地监听绑定 127.0.0.1。"), m_tunnelRow);
    tunnelHint->setWordWrap(true);
    tunnelLayout->addWidget(tunnelHint);
    layout->addWidget(m_tunnelRow);
    connect(m_tunnelButton, &QPushButton::clicked, this, &ConnectionDialog::editTunnelRules);

    // ---- 分组 ----
    m_groupCombo = new QComboBox(body);
    m_groupCombo->setEditable(true);
    m_groupCombo->setInsertPolicy(QComboBox::NoInsert); // 新分组名字在 trySave() 里手动建，不靠 QComboBox 自动插入
    layout->addWidget(fieldRow(tr("分组（可直接输入新名字）"), m_groupCombo, body));

    // ---- 标签 ----
    m_tagsEdit = new QLineEdit(body);
    m_tagsEdit->setPlaceholderText(tr("空格分隔，例如 k8s gpu idc-bj"));
    layout->addWidget(fieldRow(tr("标签"), m_tagsEdit, body));

    // ---- 登录后执行(SSH/本地) ----
    m_loginCommandRow = new QWidget(body);
    auto *loginCmdLayout = new QVBoxLayout(m_loginCommandRow);
    loginCmdLayout->setContentsMargins(0, 0, 0, 0);
    m_loginCommandEdit = new QLineEdit(m_loginCommandRow);
    m_loginCommandEdit->setFont(theme::monoFont(10));
    m_loginCommandEdit->setPlaceholderText(QStringLiteral("tmux attach || tmux new"));
    loginCmdLayout->addWidget(fieldRow(tr("登录后执行"), m_loginCommandEdit, m_loginCommandRow));
    layout->addWidget(m_loginCommandRow);

    // ---- 收藏 ----
    m_favoriteCheck = new QCheckBox(tr("收藏"), body);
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

    auto *cancelButton = new QPushButton(tr("取消"), footer);
    theme::styleButton(cancelButton, theme::ButtonVariant::Ghost);
    connect(cancelButton, &QPushButton::clicked, this, &ConnectionDialog::reject);
    footerLayout->addWidget(cancelButton);

    // 测试连接放在左边、跟"取消"一组：它不产生保存结果，语义上属于"先试试
    // 再决定"，跟右边两个落盘动作分开。
    m_testButton = new QPushButton(tr("测试连接"), footer);
    theme::styleButton(m_testButton, theme::ButtonVariant::Ghost);
    connect(m_testButton, &QPushButton::clicked, this, &ConnectionDialog::testConnection);
    footerLayout->addWidget(m_testButton);
    footerLayout->addStretch(1);

    auto *saveButton = new QPushButton(tr("保存"), footer);
    theme::styleButton(saveButton, theme::ButtonVariant::Secondary);
    connect(saveButton, &QPushButton::clicked, this, [this]() {
        if (trySave(false))
            accept();
    });
    footerLayout->addWidget(saveButton);

    auto *saveAndConnectButton = new QPushButton(tr("保存并连接"), footer);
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
    // 只在用户还没填过"非默认端口"时随协议切换默认值；手填的端口不覆盖。
    if (proto != m_lastProtocol) {
        const QString current = m_portEdit->text().trimmed();
        const quint16 oldDefault = defaultPortForProtocol(m_lastProtocol);
        const quint16 newDefault = defaultPortForProtocol(proto);
        if (current.isEmpty() || current == QString::number(oldDefault)) {
            m_portEdit->setText(newDefault != 0 ? QString::number(newDefault) : QString());
        }
        m_lastProtocol = proto;
    }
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
    m_jumpHostRow->setVisible(isSsh);
    m_tunnelRow->setVisible(isSsh);
    m_loginCommandRow->setVisible(isSsh || isLocal);
    m_testButton->setVisible(isSsh);
    // 代理那几行的显隐 + 与跳板机的互斥都在这里统一算（applyProxyVisibility()
    // 会顺带处理"配了代理才展开地址/账号行"）。
    applyProxyJumpExclusivity();
}

void ConnectionDialog::applyProxyVisibility()
{
    // 全部五个协议里，本地终端不需要代理（没有网络连接），其余四个都支持：
    // SSH（自己拨 socket，SOCKS5/HTTP 都行）、RDP（FreeRDP 自带传输层代理，
    // 两种都行）、SPICE（spice-gtk 自带的 http 代理，只支持 http）、VNC
    // （libvncclient 没有代理 API，走本机中继，见 vnc/vncrelay.h）。
    const ConnectionProtocol proto = selectedProtocol();
    const bool supported = proto != ConnectionProtocol::Local;
    const bool proxyOn =
        supported && m_proxyTypeCombo->currentData().toInt() != static_cast<int>(ProxyType::None);
    m_proxyRow->setVisible(supported);
    m_proxyHostRow->setVisible(proxyOn);
    m_proxyAuthRow->setVisible(proxyOn);
    m_proxyHintSpice->setVisible(proto == ConnectionProtocol::Spice);
}

void ConnectionDialog::applyProxyJumpExclusivity()
{
    // 两个下拉的选中项会在这里被程序改，改动又会发 currentIndexChanged
    // 绕回来，用一个标志挡住重入（Qt 只在值真的变了的时候发信号，所以不
    // 会无限递归，但重入一次会让刚设好的 enabled 状态被反过来覆盖）。
    if (m_updatingProxyJump)
        return;
    m_updatingProxyJump = true;

    if (selectedProtocol() != ConnectionProtocol::Ssh) {
        // 其它协议暂不支持代理（见 core/proxyconfig.h 的说明），跳板机也
        // 用不上，两个控件都恢复成可用，免得用户换回 SSH 时发现控件是灰的。
        m_jumpHostCombo->setEnabled(true);
        m_proxyTypeCombo->setEnabled(true);
    } else if (m_proxyTypeCombo->currentData().toInt() != static_cast<int>(ProxyType::None)) {
        m_jumpHostCombo->setCurrentIndex(0);
        m_jumpHostCombo->setEnabled(false);
        m_proxyTypeCombo->setEnabled(true);
    } else {
        m_jumpHostCombo->setEnabled(true);
        if (m_jumpHostCombo->currentData().toLongLong() != 0) {
            m_proxyTypeCombo->setCurrentIndex(0);
            m_proxyTypeCombo->setEnabled(false);
        } else {
            m_proxyTypeCombo->setEnabled(true);
        }
    }

    m_updatingProxyJump = false;
    applyProxyVisibility();
}

void ConnectionDialog::editTunnelRules()
{
    TunnelRulesDialog dialog(m_tunnelRules, this);
    if (dialog.exec() == QDialog::Accepted) {
        m_tunnelRules = dialog.rules();
        updateTunnelSummary();
    }
}

void ConnectionDialog::updateTunnelSummary()
{
    if (m_tunnelRules.isEmpty()) {
        m_tunnelSummary->setText(tr("没有保存规则"));
        m_tunnelSummary->setToolTip(QString());
        return;
    }
    QStringList lines;
    for (const TunnelRule &rule : m_tunnelRules)
        lines.append(rule.describe());
    m_tunnelSummary->setText(tr("%1 条规则：%2")
                                 .arg(m_tunnelRules.size())
                                 .arg(lines.join(QStringLiteral("；"))));
    m_tunnelSummary->setToolTip(lines.join(QLatin1Char('\n')));
}

void ConnectionDialog::loadJumpHostChoices()
{
    m_jumpHostCombo->clear();
    m_jumpHostCombo->addItem(tr("不经跳板机"), 0);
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
    const QString path = QFileDialog::getOpenFileName(this, tr("选择私钥文件"),
                                                        QDir::homePath() + QStringLiteral("/.ssh"));
    if (!path.isEmpty())
        m_privateKeyEdit->setText(path);
}

void ConnectionDialog::setEditingProfile(const ConnectionProfile &profile)
{
    m_editing = profile;
    setWindowTitle(tr("编辑连接"));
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
    m_portEdit->setText(profile.port != 0 ? QString::number(profile.port)
                                          : QString::number(defaultPortForProtocol(profile.protocol)));
    m_lastProtocol = profile.protocol;
    m_usernameEdit->setText(profile.username);
    m_authMethodCombo->setCurrentIndex(profile.authMethod == SshAuthMethod::Password ? 1 : 0);
    m_privateKeyEdit->setText(profile.privateKeyPath);
    m_savePasswordCheck->setChecked(!profile.credentialRef.isEmpty());
    const int jumpIndex = m_jumpHostCombo->findData(profile.jumpHostId);
    m_jumpHostCombo->setCurrentIndex(jumpIndex >= 0 ? jumpIndex : 0);
    // 代理：类型/地址/端口/用户名回填，**密码不回显**（跟主密码框一致，
    // 想改就直接输新的，留空则沿用密钥链里那份）。
    const ProxyConfig proxy = proxyConfigFromOptions(profile.protocolOptions);
    const int proxyTypeIndex = m_proxyTypeCombo->findData(static_cast<int>(proxy.type));
    m_proxyTypeCombo->setCurrentIndex(proxyTypeIndex >= 0 ? proxyTypeIndex : 0);
    m_proxyHostEdit->setText(proxy.host);
    m_proxyPortEdit->setText(proxy.port != 0 ? QString::number(proxy.port) : QString());
    m_proxyUsernameEdit->setText(proxy.username);
    m_proxyPasswordEdit->clear();
    m_saveProxyPasswordCheck->setChecked(!proxy.credentialRef.isEmpty());
    m_tunnelRules = tunnelRulesFromOptions(profile.protocolOptions);
    updateTunnelSummary();
    const int groupIndex = m_groupCombo->findData(profile.groupId);
    m_groupCombo->setCurrentIndex(groupIndex >= 0 ? groupIndex : 0);
    m_tagsEdit->setText(profile.tags.join(QStringLiteral(" ")));
    m_favoriteCheck->setChecked(profile.favorite);
    m_loginCommandEdit->setText(profile.loginCommand);
    applyProtocolVisibility();
}

SshConnectionTester::TestParams ConnectionDialog::testParams() const
{
    SshConnectionTester::TestParams params;
    params.host = m_hostEdit->text().trimmed();
    params.port = m_portEdit->text().toUShort();
    if (params.port == 0)
        params.port = 22;
    params.username = m_usernameEdit->text().trimmed();
    if (m_privateKeyRow->isVisible())
        params.privateKeyPath = m_privateKeyEdit->text().trimmed();

    // 密码优先用表单里刚输入的；没输入就用这条连接（编辑模式）已经存在密钥链
    // 里的那一份——不然"只想验证一下老连接"还得把密码重新打一遍。
    if (m_passwordRow->isVisible() && !m_passwordEdit->text().isEmpty()) {
        params.password = m_passwordEdit->text();
    } else if (m_editing.authMethod == SshAuthMethod::Password && !m_editing.credentialRef.isEmpty()) {
        params.password = m_credentials->loadSync(m_editing.credentialRef);
    }

    // 代理：类型/地址/端口/用户名以表单为准，密码同理（新输入优先，其次用
    // 编辑模式下这条 profile 已保存的代理密码）。
    const ProxyConfig savedProxy = proxyConfigFromOptions(m_editing.protocolOptions);
    params.proxy.type = static_cast<ProxyType>(m_proxyTypeCombo->currentData().toInt());
    if (params.proxy.isEnabled()) {
        params.proxy.host = m_proxyHostEdit->text().trimmed();
        params.proxy.port = static_cast<quint16>(m_proxyPortEdit->text().toUInt());
        params.proxy.username = m_proxyUsernameEdit->text().trimmed();
        params.proxy.credentialRef = savedProxy.credentialRef;
        if (!m_proxyPasswordEdit->text().isEmpty())
            params.proxyPassword = m_proxyPasswordEdit->text();
        else if (!savedProxy.credentialRef.isEmpty())
            params.proxyPassword = m_credentials->loadSync(savedProxy.credentialRef);
    } else {
        params.proxy = ProxyConfig();
    }

    // 跳板机与代理二选一，取舍跟 SessionWindow::createSessionForProfile() 一致：
    // 两条都配着时以代理为准（libssh 的 ProxyJump 不走我们的代理）。
    if (!params.proxy.isEnabled()) {
        const qint64 jumpId = m_jumpHostCombo->currentData().toLongLong();
        if (jumpId != 0) {
            if (const auto jump = m_store->findProfile(jumpId)) {
                params.jumpHost = sshJumpTarget(jump->username, jump->host, jump->port != 0 ? jump->port : 22);
                if (jump->authMethod == SshAuthMethod::PrivateKey) {
                    params.jumpPrivateKeyPath = jump->privateKeyPath;
                } else if (!jump->credentialRef.isEmpty()) {
                    params.jumpPassword = m_credentials->loadSync(jump->credentialRef);
                }
            }
        }
    }
    return params;
}

void ConnectionDialog::testConnection()
{
    if (selectedProtocol() != ConnectionProtocol::Ssh)
        return;

    // 只做"测之前必须有的东西"的校验，其它一律交给测试过程去发现——测试的
    // 意义就是把填错的地方指出来，这里多拦一道反而让人不知道错在哪。
    if (m_hostEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("测试连接"), tr("请先填写主机地址。"));
        return;
    }
    const bool proxyOn = m_proxyTypeCombo->currentData().toInt() != static_cast<int>(ProxyType::None);
    if (proxyOn &&
        (m_proxyHostEdit->text().trimmed().isEmpty() || m_proxyPortEdit->text().toUShort() == 0)) {
        QMessageBox::warning(this, tr("测试连接"), tr("要经代理测试，请先填写代理主机和端口。"));
        return;
    }

    SshTestDialog dialog(testParams(), this);
    dialog.exec();
}

bool ConnectionDialog::trySave(bool alsoConnect)
{
    const ConnectionProtocol protocol = selectedProtocol();

    if (m_nameEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("新建连接"), tr("请填写名称。"));
        return false;
    }
    if (protocol != ConnectionProtocol::Local && m_hostEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("新建连接"), tr("请填写主机地址。"));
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

    // 代理：类型/地址/端口/用户名进 protocol_options["proxy"]，密码进系统
    // 密钥链。本地终端这一轮不支持代理，把这条键清掉——用户把一条 SSH 连接
    // 改成本地终端再改回来时，不该莫名其妙多出一份代理配置。
    const bool proxySupported = protocol != ConnectionProtocol::Local;
    if (proxySupported) {
        ProxyConfig proxy = proxyConfigFromOptions(profile.protocolOptions);
        proxy.type = static_cast<ProxyType>(m_proxyTypeCombo->currentData().toInt());
        if (proxy.isEnabled()) {
            // SPICE 只认 http：spice-gtk 对 socks5:// 会直接报
            // "Invalid uri scheme for proxy" 然后照旧直连，绝不能让它静默地
            // 绕过用户设的代理，所以在保存这一步就拦住。
            if (protocol == ConnectionProtocol::Spice && proxy.type == ProxyType::Socks5) {
                QMessageBox::warning(this, tr("新建连接"),
                                      tr("SPICE 只支持 HTTP 代理，请把代理改成 HTTP。"));
                return false;
            }
            proxy.host = m_proxyHostEdit->text().trimmed();
            proxy.port = static_cast<quint16>(m_proxyPortEdit->text().toUInt());
            proxy.username = m_proxyUsernameEdit->text().trimmed();
            if (proxy.host.isEmpty() || proxy.port == 0) {
                QMessageBox::warning(this, tr("新建连接"),
                                      tr("请填写代理主机和端口，或者把代理改成不使用。"));
                return false;
            }
            if (savePasswordsAllowed && m_saveProxyPasswordCheck->isChecked() &&
                !m_proxyPasswordEdit->text().isEmpty()) {
                if (proxy.credentialRef.isEmpty())
                    proxy.credentialRef = CredentialStore::newCredentialRef();
                m_credentials->store(proxy.credentialRef, m_proxyPasswordEdit->text(),
                                      [](bool ok, QString err) {
                                          if (!ok)
                                              qWarning() << "[tatoterm] 代理密码写入系统密钥链失败:" << err;
                                      });
            } else if (!m_saveProxyPasswordCheck->isChecked()) {
                // 取消保存：只断开引用，密钥链里那条留着（跟主密码同样的做法，
                // 不动它——万一是别的连接也在用的 key 就麻烦了）。
                proxy.credentialRef.clear();
            }
        } else {
            // 关掉代理时一并清掉地址/账号/密码引用，不留隐性数据。
            proxy = ProxyConfig();
        }
        setProxyConfigInOptions(&profile.protocolOptions, proxy);
    } else {
        profile.protocolOptions.remove(QStringLiteral("proxy"));
    }

    // 端口转发规则：只有 SSH 才有。换成别的协议时把键清掉，跟代理同样
    // 的处理——用户把 SSH 改成本地终端再改回来，不该莫名多出一份规则。
    if (protocol == ConnectionProtocol::Ssh)
        setTunnelRulesInOptions(&profile.protocolOptions, m_tunnelRules);
    else
        profile.protocolOptions.remove(QStringLiteral("tunnels"));

    if (profile.id == 0) {
        const qint64 id = m_store->addProfile(profile);
        if (id == 0) {
            QMessageBox::warning(this, tr("新建连接"),
                                  tr("保存失败：%1").arg(m_store->errorString()));
            return false;
        }
        profile.id = id;
    } else if (!m_store->updateProfile(profile)) {
        QMessageBox::warning(this, tr("编辑连接"),
                              tr("保存失败：%1").arg(m_store->errorString()));
        return false;
    }

    m_savedProfile = profile;
    m_connectAfterSave = alsoConnect;
    return true;
}
