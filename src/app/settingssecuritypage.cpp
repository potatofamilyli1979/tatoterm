#include "app/settingssecuritypage.h"
#include "app/sshkeysdialog.h"

#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSysInfo>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>

#include "app/auditlogdialog.h"
#include "app/settingsswitch.h"
#include "app/settingswidgets.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "style/theme.h"

namespace
{
// "删除"这类表格里的可点文字，跟 team/teamdetailpanel.cpp 的 ClickableLabel
// 是同一个手法——放进单元格当操作按钮用。
class ClickableLabel : public QLabel
{
public:
    ClickableLabel(const QString &text, QWidget *parent) : QLabel(text, parent)
    {
        setProperty("accentText", true);
        setCursor(Qt::PointingHandCursor);
    }
    std::function<void()> onClick;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
        QLabel::mousePressEvent(event);
    }
};
} // namespace

SettingsSecurityPage::SettingsSecurityPage(TrustStore *trustStore, ProfileStore *profileStore,
                                            CredentialStore *credentialStore, SyncClient *syncClient,
                                            QWidget *parent)
    : QWidget(parent), m_trustStore(trustStore), m_profileStore(profileStore),
      m_credentialStore(credentialStore), m_syncClient(syncClient)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace4());

    // ── 密钥链状态卡片(静态展示，不声称一个查不到的"已解锁"状态) ──
    auto *statusCard = new QWidget(this);
    statusCard->setObjectName(QStringLiteral("KeychainStatus"));
    statusCard->setAttribute(Qt::WA_StyledBackground, true);
    auto *statusLayout = new QHBoxLayout(statusCard);
    statusLayout->setContentsMargins(0, 0, 0, 0);
    statusLayout->setSpacing(theme::kSpace3());
    auto *statusDot = new QLabel(statusCard);
    statusDot->setFixedSize(5, 5);
    statusDot->setStyleSheet(QStringLiteral("background: %1;").arg(theme::accent().name()));
    statusLayout->addWidget(statusDot, 0, Qt::AlignVCenter);
    auto *statusText = new QLabel(
        tr("系统密钥链（%1，通过 qtkeychain 接入，具体后端取决于当前系统）")
            .arg(QSysInfo::kernelType() == QStringLiteral("linux") ? QStringLiteral("libsecret / KWallet")
                                                                    : tr("系统凭据管理器")),
        statusCard);
    statusText->setWordWrap(true);
    statusLayout->addWidget(statusText, 1);
    root->addWidget(statusCard);

    // ── 凭据(除了"清除全部凭据"按钮，这一节全部 UI 占位，见头文件注释) ──
    auto *credentialSection = new QVBoxLayout();
    credentialSection->setSpacing(theme::kSpace2());
    credentialSection->addWidget(settingswidgets::makeSectionHeading(this, tr("凭据")));
    auto *credentialRows = new QVBoxLayout();
    credentialRows->setContentsMargins(0, 0, 0, 0);
    credentialRows->setSpacing(0);

    QSettings settings;

    auto *savePasswordSwitch = new SettingsSwitch(this);
    // 全局开关——关掉之后 ConnectionDialog 的"保存到系统密钥链"复选框整个
    // 锁死不勾，见 connectiondialog.cpp 里对 security/savePasswords 的两处
    // 读取(UI 初始态 + 真正落盘前再判一次，后者是防 fillFromProfile() 编辑
    // 已有连接时把复选框重新勾上绕过去)。
    savePasswordSwitch->setChecked(settings.value(QStringLiteral("security/savePasswords"), true).toBool());
    connect(savePasswordSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("security/savePasswords"), checked);
    });
    credentialRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("保存密码与私钥口令"), tr("只进系统密钥链，永不上传服务器"),
        savePasswordSwitch));

    // "空闲多久后要求重新解锁"——qtkeychain/libsecret 没有"已解锁/已锁定"这个
    // 可查询、可强制触发的概念(见头文件注释)，选了也没有真实的锁定动作可以
    // 执行，继续保留成占位，不接 onSelect。
    auto *lockAfterSeg = settingswidgets::makeSegmented(
        this, {tr("15 分钟"), tr("1 小时"), tr("不要求")}, 1, nullptr);
    credentialRows->addWidget(
        settingswidgets::makeSettingsRow(this, tr("空闲多久后要求重新解锁"), QString(), lockAfterSeg));

    auto *sshAgentSwitch = new SettingsSwitch(this);
    // 全局开关，对全部 SSH 连接生效(见 sshsession.cpp)——不是设计稿原文
    // "仅在单条连接上按需开启"那种按连接覆盖的粒度：那需要先把
    // ConnectionProfile::protocolOptions 接成真的会被读取的字段，这一轮
    // 不做，跟远程桌面页的限制是同一个原因，提示文案照实改了，不能挂一个
    // 做不到的承诺在上面。
    sshAgentSwitch->setChecked(settings.value(QStringLiteral("security/sshAgentForwarding"), false).toBool());
    connect(sshAgentSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("security/sshAgentForwarding"), checked);
    });
    auto *sshAgentRow = settingswidgets::makeSettingsRow(
        this, tr("SSH agent 转发"), tr("对交互式 SSH 会话生效，默认关闭；连接前会提示风险"), sshAgentSwitch);
    settingswidgets::markLastRow(sshAgentRow);
    credentialRows->addWidget(sshAgentRow);

    credentialSection->addLayout(credentialRows);
    root->addLayout(credentialSection);

    // ── SSH 密钥 ──
    auto *keysHeader = new QHBoxLayout();
    keysHeader->addWidget(settingswidgets::makeSectionHeading(this, tr("SSH 密钥")));
    keysHeader->addStretch(1);
    auto *manageKeys = new QPushButton(tr("管理密钥…"), this);
    theme::styleButton(manageKeys, theme::ButtonVariant::Secondary);
    connect(manageKeys, &QPushButton::clicked, this, [this]() {
        SshKeysDialog dialog(this);
        dialog.exec();
    });
    keysHeader->addWidget(manageKeys);
    root->addLayout(keysHeader);

    // ── 主机指纹(真实数据) ──
    auto *fingerprintHeader = new QHBoxLayout();
    fingerprintHeader->addWidget(settingswidgets::makeSectionHeading(this, tr("主机指纹")));
    fingerprintHeader->addStretch(1);
    m_countLabel = new QLabel(this);
    theme::styleDynamic(m_countLabel, [this]() {
        m_countLabel->setStyleSheet(QStringLiteral("color: %1; font-family: 'IBM Plex Mono', monospace; font-size: 11px;")
                                         .arg(theme::cssRgba(theme::textAlpha(55))));
    });
    fingerprintHeader->addWidget(m_countLabel);
    root->addLayout(fingerprintHeader);

    m_table = new QTableWidget(0, 4, this);
    m_table->setObjectName(QStringLiteral("FingerprintTable"));
    // 列名用真实 schema 的字段("协议"，rdp/spice/vnc)而不是设计稿画的"算法"
    // (那是给假想中的 SSH known_hosts 场景画的例子，TrustStore 目前只有 RDP
    // 一个真实调用方，见 core/truststore.h 顶部注释)。
    m_table->setHorizontalHeaderLabels(
        {tr("主机"), tr("协议"), tr("指纹"), QStringLiteral("")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 220);
    m_table->setColumnWidth(1, 90);
    m_table->setColumnWidth(3, 60);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    root->addWidget(m_table, 1);

    // ── 底部 ──
    auto *footer = new QHBoxLayout();
    // 原文案"记录指纹变更与凭据读取"不准确——CredentialStore 完全没有读取
    // 日志这回事，TrustStore 的 fingerprint_audit_log 表只记指纹变更，
    // 顺手改成如实的文案，不然点开一个只有指纹记录的日志会觉得"凭据读取"
    // 那部分是不是没做对。
    auto *auditHint = new QLabel(tr("审计日志只记录主机指纹变更事件"), this);
    theme::styleDynamic(auditHint, [auditHint]() {
        auditHint->setStyleSheet(QStringLiteral("color: %1; font-family: 'IBM Plex Mono', monospace; font-size: 11px;")
                                      .arg(theme::cssRgba(theme::textAlpha(55))));
    });
    footer->addWidget(auditHint);
    footer->addStretch(1);
    auto *auditButton = new QPushButton(tr("打开审计日志"), this);
    theme::styleButton(auditButton, theme::ButtonVariant::Ghost);
    connect(auditButton, &QPushButton::clicked, this, [this]() {
        auto *dialog = new AuditLogDialog(m_trustStore, m_syncClient, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    footer->addWidget(auditButton);
    auto *clearAllButton = new QPushButton(tr("清除全部凭据"), this);
    theme::styleButton(clearAllButton, theme::ButtonVariant::Secondary);
    connect(clearAllButton, &QPushButton::clicked, this, &SettingsSecurityPage::handleClearAllCredentials);
    footer->addWidget(clearAllButton);
    root->addLayout(footer);

    reloadFingerprints();
}

void SettingsSecurityPage::reloadFingerprints()
{
    if (m_trustStore == nullptr)
        return;
    const QVector<TrustedFingerprint> fingerprints = m_trustStore->listTrustedFingerprints();
    m_countLabel->setText(tr("%1 条已知主机").arg(fingerprints.size()));
    m_table->setRowCount(fingerprints.size());
    for (int i = 0; i < fingerprints.size(); ++i) {
        const TrustedFingerprint &fp = fingerprints.at(i);
        m_table->setItem(i, 0, new QTableWidgetItem(QStringLiteral("%1:%2").arg(fp.host).arg(fp.port)));
        m_table->setItem(i, 1, new QTableWidgetItem(fp.protocol));
        m_table->setItem(i, 2, new QTableWidgetItem(fp.fingerprint));
        auto *deleteLabel = new ClickableLabel(tr("删除"), m_table);
        deleteLabel->setAlignment(Qt::AlignCenter);
        const QString host = fp.host;
        const quint16 port = fp.port;
        const QString protocol = fp.protocol;
        deleteLabel->onClick = [this, host, port, protocol]() {
            // 回调是从这个单元格 widget 自己的 mousePressEvent 里同步调用的，
            // handleDeleteFingerprint() 会触发 reloadFingerprints() 重建整个
            // 表格(包括销毁这个单元格 widget 自己)——照抄
            // team/teamdetailpanel.cpp 同款场景的做法，延后到下一个事件循环
            // 再做，不在当前调用栈里销毁调用方自己。
            QTimer::singleShot(0, this, [this, host, port, protocol]() {
                handleDeleteFingerprint(host, port, protocol);
            });
        };
        m_table->setCellWidget(i, 3, deleteLabel);
    }
}

void SettingsSecurityPage::handleDeleteFingerprint(const QString &host, quint16 port, const QString &protocol)
{
    if (m_trustStore == nullptr)
        return;
    m_trustStore->deleteTrustedFingerprint(host, port, protocol);
    reloadFingerprints();
}

void SettingsSecurityPage::handleClearAllCredentials()
{
    if (m_profileStore == nullptr || m_credentialStore == nullptr)
        return;
    const QVector<ConnectionProfile> profiles = m_profileStore->listProfiles();
    QVector<QString> refs;
    for (const ConnectionProfile &profile : profiles) {
        if (!profile.credentialRef.isEmpty())
            refs.append(profile.credentialRef);
    }
    if (refs.isEmpty()) {
        QMessageBox::information(this, tr("清除全部凭据"), tr("没有已保存的凭据。"));
        return;
    }
    const auto answer = QMessageBox::question(
        this, tr("清除全部凭据"),
        tr("将删除系统密钥链里保存的 %1 条连接密码/私钥口令，下次连接需要重新输入。此操作不可撤销，确定继续吗？")
            .arg(refs.size()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    // 逐个删除是 fire-and-forget(CredentialStore::remove() 本来就没有回调)，
    // 不等全部完成再提示——这几十条最多也就几十个 job，用户体感上是即时的。
    for (const QString &ref : refs)
        m_credentialStore->remove(ref);
}
