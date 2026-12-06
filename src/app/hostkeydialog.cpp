#include "app/hostkeydialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "style/theme.h"

namespace
{
QLabel *monoLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setStyleSheet(QStringLiteral("font: 11px 'IBM Plex Mono'; color: %1;")
                             .arg(theme::cssRgba(theme::textAlpha(85))));
    label->setWordWrap(true);
    return label;
}
} // namespace

HostKeyDialog::HostKeyDialog(SshWorker::HostKeyStatus status, const QString &host, quint16 port,
                             const QString &newFingerprint, const QString &oldFingerprint, QWidget *parent)
    : FramelessDialog(parent), m_status(status)
{
    setWindowTitle(tr("主机身份确认"));
    setFixedWidth(620);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    QString title;
    QString warning;
    switch (status) {
    case SshWorker::HostKeyStatus::Unknown:
        title = tr("第一次连接这台主机");
        warning = tr("本地还没有这台主机的指纹记录。确认指纹和服务器管理员给的一致后，"
                     "再信任并继续。");
        break;
    case SshWorker::HostKeyStatus::Changed:
        title = tr("⚠ 这台主机的指纹变了");
        warning = tr("这可能是服务器重装/换了密钥，也可能是有人在中间冒充它。"
                     "**默认拒绝**；只有在你已经通过另一个可信渠道核对过新指纹时，"
                     "才勾选下面的确认框继续。");
        break;
    case SshWorker::HostKeyStatus::Other:
        title = tr("这台主机换了一种密钥类型");
        warning = tr("本地记录的是另一种类型的密钥，无法直接比对。"
                     "同样可能是中间人；核对新指纹之前不要继续。");
        break;
    default:
        title = tr("无法校验主机指纹");
        warning = tr("无法完成指纹校验。不确定时请拒绝。");
        break;
    }

    auto *titleLabel = new QLabel(title, this);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(titleFont.pointSize() + 3);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    if (status == SshWorker::HostKeyStatus::Changed || status == SshWorker::HostKeyStatus::Other)
        titleLabel->setStyleSheet(QStringLiteral("color: %1;").arg(QColor(0xc0, 0x76, 0x5c).name()));
    layout->addWidget(titleLabel);

    auto *target = monoLabel(QStringLiteral("%1:%2").arg(host).arg(port), this);
    layout->addWidget(target);

    // 翻译里用 **...** 强调，但 QLabel 默认不渲染 Markdown；直接去掉标记，
    // 靠上面的红色标题表达严重性。
    warning.replace(QStringLiteral("**"), QString());
    auto *warningLabel = new QLabel(warning, this);
    warningLabel->setWordWrap(true);
    layout->addWidget(warningLabel);

    if (!oldFingerprint.isEmpty()) {
        layout->addWidget(new QLabel(tr("本地记录的旧指纹"), this));
        layout->addWidget(monoLabel(oldFingerprint, this));
    }
    layout->addWidget(new QLabel(oldFingerprint.isEmpty() ? tr("服务器指纹") : tr("服务器当前的新指纹"), this));
    layout->addWidget(monoLabel(newFingerprint.isEmpty() ? tr("（读取不到）") : newFingerprint, this));

    if (status == SshWorker::HostKeyStatus::Changed || status == SshWorker::HostKeyStatus::Other) {
        m_acknowledge = new QCheckBox(tr("我已通过可信渠道核对新指纹，确认这不是中间人"), this);
        m_acknowledge->setObjectName(QStringLiteral("HostKeyAck"));
        layout->addWidget(m_acknowledge);
    }

    m_remember = new QCheckBox(status == SshWorker::HostKeyStatus::Unknown
                                   ? tr("信任并记住这台主机（写入 known_hosts）")
                                   : tr("同时更新本地 known_hosts（以后不再提示这个新指纹）"),
                               this);
    m_remember->setObjectName(QStringLiteral("HostKeyRemember"));
    m_remember->setChecked(status == SshWorker::HostKeyStatus::Unknown);
    layout->addWidget(m_remember);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *reject = new QPushButton(tr("拒绝"), this);
    reject->setObjectName(QStringLiteral("HostKeyReject"));
    theme::styleButton(reject, status == SshWorker::HostKeyStatus::Unknown ? theme::ButtonVariant::Ghost
                                                                          : theme::ButtonVariant::Primary);
    m_continue = new QPushButton(tr("仍然继续"), this);
    m_continue->setObjectName(QStringLiteral("HostKeyContinue"));
    theme::styleButton(m_continue, status == SshWorker::HostKeyStatus::Unknown ? theme::ButtonVariant::Primary
                                                                              : theme::ButtonVariant::Secondary);
    buttons->addWidget(reject);
    buttons->addWidget(m_continue);
    layout->addLayout(buttons);

    if (m_acknowledge != nullptr) {
        m_continue->setEnabled(false);
        connect(m_acknowledge, &QCheckBox::toggled, this, [this](bool checked) {
            m_continue->setEnabled(checked);
        });
    }
    connect(reject, &QPushButton::clicked, this, &HostKeyDialog::reject);
    connect(m_continue, &QPushButton::clicked, this, &HostKeyDialog::acceptWithContinue);
    // 变化场景下默认焦点放在拒绝上：误按回车不会接受新指纹。
    (m_acknowledge != nullptr ? static_cast<QWidget *>(reject) : static_cast<QWidget *>(m_continue))->setFocus();
}

bool HostKeyDialog::remember() const
{
    return m_remember != nullptr && m_remember->isChecked();
}

void HostKeyDialog::acceptWithContinue()
{
    if (m_acknowledge != nullptr && !m_acknowledge->isChecked())
        return;
    m_accepted = true;
    accept();
}
