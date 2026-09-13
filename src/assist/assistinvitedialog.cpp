#include "assist/assistinvitedialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "app/settingswidgets.h"
#include "assist/assistapi.h"
#include "core/syncclient.h"
#include "style/theme.h"
#include "team/teamstore.h"

namespace
{
QLabel *makeCaption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(
            QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    return label;
}

QLabel *makeBody(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(
            QStringLiteral("font-size: 13px; color: %1;").arg(theme::cssRgba(theme::textAlpha(88))));
    });
    return label;
}
} // namespace

AssistInviteDialog::AssistInviteDialog(TeamStore *teams, SyncClient *sync, const QString &targetLabel,
                                        QWidget *parent)
    : FramelessDialog(parent), m_teams(teams), m_sync(sync), m_targetLabel(targetLabel)
{
    setWindowTitle(tr("邀请远程协助"));
    setFixedWidth(440);
    m_api = new AssistApi(sync, this);
    buildUi(targetLabel);
}

void AssistInviteDialog::buildUi(const QString &targetLabel)
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace3());
    layout->setSpacing(theme::kSpace3());

    // ── 表单（发出去之后会被换成"等待接受"那一屏）──
    m_formWidget = new QWidget(this);
    auto *form = new QVBoxLayout(m_formWidget);
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(theme::kSpace3());

    m_teamCombo = new QComboBox(m_formWidget);
    m_memberCombo = new QComboBox(m_formWidget);
    form->addWidget(makeCaption(tr("团队"), m_formWidget));
    form->addWidget(m_teamCombo);
    form->addWidget(makeCaption(tr("请谁协助"), m_formWidget));
    form->addWidget(m_memberCombo);

    form->addWidget(makeCaption(tr("对方可以做什么"), m_formWidget));
    // 默认只读——设计 §9.1："默认只读，主人随时可以升到可操作"。互斥控制权
    // 是会话里的事（谁能打字），跟这里的"能不能打字"（scope）是两个维度，但
    // 起点必须是权限最小的那个。
    m_scopeSegmented = settingswidgets::makeSegmented(
        m_formWidget, {tr("只能看"), tr("可以操作")}, 0, [this](int index) {
            m_scope = index == 1 ? QStringLiteral("control") : QStringLiteral("view");
        });
    form->addWidget(m_scopeSegmented);

    form->addWidget(makeCaption(tr("共享内容"), m_formWidget));
    form->addWidget(makeBody(targetLabel.isEmpty() ? tr("当前会话")
                                                   : tr("%1（只共享这一个会话）").arg(targetLabel),
                             m_formWidget));

    m_hintLabel = makeBody(QString(), m_formWidget);
    m_hintLabel->hide();
    form->addWidget(m_hintLabel);

    layout->addWidget(m_formWidget);

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_sendButton = buttonBox->addButton(tr("发送邀请"), QDialogButtonBox::AcceptRole);
    theme::styleButton(m_sendButton, theme::ButtonVariant::Primary);
    m_cancelButton = buttonBox->button(QDialogButtonBox::Cancel);
    if (m_cancelButton != nullptr)
        theme::styleButton(m_cancelButton, theme::ButtonVariant::Secondary);
    connect(m_cancelButton, &QPushButton::clicked, this, &AssistInviteDialog::reject);
    connect(m_sendButton, &QPushButton::clicked, this, &AssistInviteDialog::sendInvite);
    layout->addWidget(buttonBox);

    // 填团队列表。没有团队 / 没有可选成员时**说清楚为什么**，而不是让主按钮
    // 灰着不解释——"为什么点不了"是最容易让人以为程序坏了的一种状态。
    const QVector<Team> mine = m_teams != nullptr ? m_teams->myTeams() : QVector<Team>();
    bool hasCandidate = false;
    for (const Team &team : mine) {
        m_teamCombo->addItem(team.name.isEmpty() ? team.id : team.name, team.id);
        for (const TeamMember &member : team.members) {
            if (member.status == MemberStatus::Active && member.email != TeamStore::currentUserEmail())
                hasCandidate = true;
        }
    }
    connect(m_teamCombo, &QComboBox::currentIndexChanged, this, [this]() { refreshMembers(); });
    refreshMembers();

    if (mine.isEmpty()) {
        showError(tr("你还没有加入任何团队。远程协助只在同一个团队的成员之间进行——"
                     "先去「团队」里建一个团队、把对方加进来。"));
        m_sendButton->setEnabled(false);
    } else if (!hasCandidate) {
        showError(tr("这些团队里还没有别的成员（或者成员还没接受邀请）。"
                     "协助只能在同一个团队的成员之间进行。"));
        m_sendButton->setEnabled(false);
    }
}

void AssistInviteDialog::refreshMembers()
{
    m_memberCombo->clear();
    if (m_teams == nullptr || m_teamCombo->currentIndex() < 0)
        return;
    const QString teamId = m_teamCombo->currentData().toString();
    const auto team = m_teams->findTeam(teamId);
    if (!team.has_value())
        return;
    const QString self = TeamStore::currentUserEmail();
    for (const TeamMember &member : team->members) {
        if (member.status != MemberStatus::Active || member.email == self)
            continue;
        // 显示名 + 邮箱：团队里可能有同名的人，邮箱才是唯一身份。邮箱拿不到
        // （对方还没被解析成真实用户之类）就至少把 user id 写出来——总比一行
        // 空的自的小项好，用户至少知道"有这么个人"。
        QString label;
        if (!member.name.isEmpty() && !member.email.isEmpty())
            label = tr("%1（%2）").arg(member.name, member.email);
        else if (!member.email.isEmpty())
            label = member.email;
        else if (!member.name.isEmpty())
            label = member.name;
        else if (member.userId > 0)
            label = tr("团队成员 #%1").arg(member.userId);
        else
            label = tr("（未命名的成员）");
        // data 存**服务端 user id**（拿不到时存邮箱兼底）——邀请接口吃的就是这个。
        m_memberCombo->addItem(label, member.userId > 0 ? member.userId : QVariant(member.email));
    }
    if (m_memberCombo->count() == 0)
        m_memberCombo->addItem(tr("（这个团队里没有其他成员）"), QString());
}

void AssistInviteDialog::sendInvite()
{
    const QString teamId = m_teamCombo->currentData().toString();
    // data 里可能是服务端 user id（整数）也可能是邮箱，见 refreshMembers()。
    const QVariant memberData = m_memberCombo->currentData();
    bool idOk = false;
    const int helperUserId = memberData.toString().toInt(&idOk);
    const QString email = idOk ? QString() : memberData.toString();
    if (teamId.isEmpty() || (!idOk && email.isEmpty())) {
        showError(tr("请先选择团队与协助人。"));
        return;
    }
    m_sendButton->setEnabled(false);
    // target_kinds 里写 "terminal"：v1 只共享终端，服务端/对方界面据此显示
    // "共享的是终端"（远程桌面那条路是 P2，见设计 §7.2）。
    m_api->requestAssist(teamId, idOk ? helperUserId : 0, email,
                         m_scope,
                         QStringList{m_targetLabel.isEmpty() ? tr("当前会话") : m_targetLabel},
                         QStringList{QStringLiteral("terminal")}, false,
                         [this](bool ok, const QJsonObject &payload, const QString &error) {
                             if (!ok) {
                                 m_sendButton->setEnabled(true);
                                 showError(error);
                                 return;
                             }
                             m_sessionId = AssistApi::sessionIdOf(payload);
                             showWaitingState();
                             emit inviteSent(m_sessionId, m_scope);
                         });
}

void AssistInviteDialog::showWaitingState()
{
    m_formWidget->setEnabled(false);
    m_hintLabel->show();
    m_hintLabel->setText(tr("邀请已发出，正在等对方接受……对方接受之后，这个会话就会"
                            "开始共享（tab 上会显示正在协助）。"));
    m_sendButton->setEnabled(false);
    m_sendButton->hide();
    if (m_cancelButton != nullptr)
        m_cancelButton->setText(tr("取消邀请"));
}

void AssistInviteDialog::showError(const QString &message)
{
    m_hintLabel->setText(message);
    m_hintLabel->show();
}

void AssistInviteDialog::markAccepted()
{
    // 接受之后这个窗口的使命就结束了（"正在共享"的常驻标记在 tab 与状态栏上，
    // 见设计 §9.3——不能只在弹窗里响一下就消失）。
    accept();
}

void AssistInviteDialog::markDeclined()
{
    // 退回可编辑状态：对方拒了，但很可能只是要换个人/换权限再发一次。
    m_sessionId.clear();
    m_formWidget->setEnabled(true);
    m_sendButton->show();
    m_sendButton->setEnabled(true);
    if (m_cancelButton != nullptr)
        m_cancelButton->setText(tr("取消"));
    showError(tr("对方拒绝了这次协助请求。"));
}

void AssistInviteDialog::reject()
{
    if (!m_sessionId.isEmpty()) {
        const QString sessionId = m_sessionId;
        m_sessionId.clear();
        // 撤销：这条还停在 requested，主人主动结束它（幂等）。**失败也不提示**：
        // 本地这个窗口已经关了，不需要为了"服务端那边没撤销掉"再拦一次用户。
        m_api->end(sessionId, QStringLiteral("owner_ended"),
                   [](bool, const QJsonObject &, const QString &) {});
        emit cancelled(sessionId);
    }
    QDialog::reject();
}
