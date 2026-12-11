#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "core/connectionprofile.h"
#include "core/tunnelrules.h"
#include "ssh/sshconnectiontester.h"

class ProfileStore;
class CredentialStore;
class QLineEdit;
class QComboBox;
class QCheckBox;
class QPushButton;
class QButtonGroup;
class QLabel;

// 新建/编辑连接的表单对话框，对应设计稿 2a 的"04 新建/编辑连接"。
// Phase 1 范围内只有 本地/SSH 两种协议能真正"连接"；RDP/SPICE/VNC 现在
// 也能在这里填表单存下来(存量数据），点"连接"会提示协议还没实现——不因为
// 协议还没做完就不让用户先把连接信息记下来，等 Phase 2-4 做完对应协议，
// 存量数据直接可用，不需要用户重新录入。
class ConnectionDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit ConnectionDialog(ProfileStore *store, CredentialStore *credentials, QWidget *parent = nullptr);

    // 传入已有 id 的 profile 进入编辑模式，预填所有字段。
    void setEditingProfile(const ConnectionProfile &profile);

    // exec() 返回 QDialog::Accepted 之后，调用方用这两个方法拿结果。
    ConnectionProfile savedProfile() const { return m_savedProfile; }
    bool connectAfterSave() const { return m_connectAfterSave; }

private:
    void buildUi();
    void applyProtocolVisibility();
    // 代理各行的显隐（仅 SSH、且真的配了代理时才展开地址/账号那几行）。
    void applyProxyVisibility();
    // 代理与跳板机二选一：选了代理就清掉并锁住跳板机，反之亦然。
    void applyProxyJumpExclusivity();
    // 端口转发规则：连接设置里编辑，保存进 protocol_options["tunnels"]，
    // 连上之后由 SshSession 自动启动。
    void editTunnelRules();
    void updateTunnelSummary();
    void loadJumpHostChoices();
    void loadGroupChoices();
    void fillFromProfile(const ConnectionProfile &profile);
    ConnectionProtocol selectedProtocol() const;
    bool trySave(bool alsoConnect);
    // 「测试连接」：把表单里当前填的内容拼成一份连接参数交给测试弹窗，
    // **不落盘、不改 profile**——用户填错了还能回来接着改。
    SshConnectionTester::TestParams testParams() const;
    void testConnection();
    void browsePrivateKey();

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    ConnectionProfile m_editing; // id==0 表示新建
    ConnectionProfile m_savedProfile;
    bool m_connectAfterSave = false;

    QButtonGroup *m_protocolGroup = nullptr;
    QVector<QPushButton *> m_protocolButtons; // 顺序对应 Ssh/Local/Rdp/Spice/Vnc

    QLineEdit *m_nameEdit = nullptr;
    QLineEdit *m_hostEdit = nullptr;
    QLineEdit *m_portEdit = nullptr;
    ConnectionProtocol m_lastProtocol = ConnectionProtocol::Ssh;
    QLineEdit *m_usernameEdit = nullptr;
    QComboBox *m_authMethodCombo = nullptr;
    QLineEdit *m_privateKeyEdit = nullptr;
    QLineEdit *m_passwordEdit = nullptr;
    QCheckBox *m_savePasswordCheck = nullptr;
    QComboBox *m_jumpHostCombo = nullptr;
    // 代理(仅 SSH，与跳板机二选一)。类型/地址/端口/账号写进
    // protocol_options["proxy"]，密码进系统密钥链，见 core/proxyconfig.h。
    QComboBox *m_proxyTypeCombo = nullptr;
    QLineEdit *m_proxyHostEdit = nullptr;
    QLineEdit *m_proxyPortEdit = nullptr;
    QLineEdit *m_proxyUsernameEdit = nullptr;
    QLineEdit *m_proxyPasswordEdit = nullptr;
    QCheckBox *m_saveProxyPasswordCheck = nullptr;
    QWidget *m_tunnelRow = nullptr;
    QLabel *m_tunnelSummary = nullptr;
    QPushButton *m_tunnelButton = nullptr;
    QVector<TunnelRule> m_tunnelRules;
    // SPICE 专属说明（spice-gtk 只支持 http 代理，且不接受带特殊字符的账号
    // 密码），只在选中的协议是 SPICE 时显示。
    QLabel *m_proxyHintSpice = nullptr;
    // applyProxyJumpExclusivity() 会反过来改两个下拉的选中项，防重入用。
    bool m_updatingProxyJump = false;
    QComboBox *m_groupCombo = nullptr;
    QLineEdit *m_tagsEdit = nullptr;
    QCheckBox *m_favoriteCheck = nullptr;
    QLineEdit *m_loginCommandEdit = nullptr;
    // 只有 SSH 才显示（见 applyProtocolVisibility()），别的协议没有"测试"这回事。
    QPushButton *m_testButton = nullptr;

    // 按协议显隐的整行(label+input 一起)。
    QWidget *m_hostRow = nullptr;
    QWidget *m_usernameRow = nullptr;
    QWidget *m_authRow = nullptr;
    QWidget *m_privateKeyRow = nullptr;
    QWidget *m_passwordRow = nullptr;
    QWidget *m_jumpHostRow = nullptr;
    QWidget *m_proxyRow = nullptr;
    QWidget *m_proxyHostRow = nullptr;
    QWidget *m_proxyAuthRow = nullptr;
    QWidget *m_loginCommandRow = nullptr;
};
