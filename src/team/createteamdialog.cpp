#include "team/createteamdialog.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include "style/theme.h"
#include "team/teammodels.h"
#include "team/teamstore.h"

namespace
{
QLabel *makeCaption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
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

CreateTeamDialog::CreateTeamDialog(TeamStore *store, QWidget *parent) : FramelessDialog(parent), m_store(store)
{
    setWindowTitle(QStringLiteral("创建团队"));
    setFixedWidth(420);

    auto *root = bodyLayout(); // 0 边距/0 间距——正文/底栏各自管自己的内边距，footer 的分隔线才能顶到卡片边缘

    auto *body = new QWidget(this);
    auto *formLayout = new QVBoxLayout(body);
    formLayout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    formLayout->setSpacing(theme::kSpace3());

    m_nameEdit = new QLineEdit(body);
    formLayout->addWidget(fieldRow(QStringLiteral("团队名称"), m_nameEdit, body));

    m_orgEdit = new QLineEdit(body);
    formLayout->addWidget(fieldRow(QStringLiteral("组织"), m_orgEdit, body));

    m_descriptionEdit = new QPlainTextEdit(body);
    m_descriptionEdit->setFixedHeight(64);
    formLayout->addWidget(fieldRow(QStringLiteral("描述"), m_descriptionEdit, body));

    auto *joinModeRow = new QWidget(body);
    auto *joinModeLayout = new QHBoxLayout(joinModeRow);
    joinModeLayout->setContentsMargins(0, 0, 0, 0);
    joinModeLayout->setSpacing(theme::kSpace3());
    joinModeLayout->addWidget(makeCaption(QStringLiteral("加入方式"), joinModeRow));
    auto *segmented = new QWidget(joinModeRow);
    segmented->setObjectName(QStringLiteral("Segmented"));
    auto *segmentedLayout = new QHBoxLayout(segmented);
    segmentedLayout->setContentsMargins(0, 0, 0, 0);
    segmentedLayout->setSpacing(0);
    auto *joinModeGroup = new QButtonGroup(this);
    joinModeGroup->setExclusive(true);
    m_requiresApprovalButton = new QToolButton(segmented);
    m_requiresApprovalButton->setText(QStringLiteral("需审批"));
    m_requiresApprovalButton->setCheckable(true);
    m_requiresApprovalButton->setChecked(true);
    m_inviteOnlyButton = new QToolButton(segmented);
    m_inviteOnlyButton->setText(QStringLiteral("仅邀请"));
    m_inviteOnlyButton->setCheckable(true);
    joinModeGroup->addButton(m_requiresApprovalButton);
    joinModeGroup->addButton(m_inviteOnlyButton);
    segmentedLayout->addWidget(m_requiresApprovalButton);
    segmentedLayout->addWidget(m_inviteOnlyButton);
    joinModeLayout->addWidget(segmented);
    joinModeLayout->addStretch(1);
    formLayout->addWidget(joinModeRow);

    root->addWidget(body);

    auto *footer = new QWidget(this);
    footer->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(footer, [footer]() {
        footer->setStyleSheet(
            QStringLiteral("border-top: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    footerLayout->setSpacing(theme::kSpace2());
    m_footerHintLabel = makeCaption(QStringLiteral("你将成为管理员"), footer);
    footerLayout->addWidget(m_footerHintLabel);
    footerLayout->addStretch(1);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), footer);
    theme::styleButton(cancelButton, theme::ButtonVariant::Ghost);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    footerLayout->addWidget(cancelButton);
    m_confirmButton = new QPushButton(QStringLiteral("创建"), footer);
    theme::styleButton(m_confirmButton, theme::ButtonVariant::Primary);
    connect(m_confirmButton, &QPushButton::clicked, this, &CreateTeamDialog::handleConfirmClicked);
    footerLayout->addWidget(m_confirmButton);
    root->addWidget(footer);
}

void CreateTeamDialog::setEditingTeam(const Team &team)
{
    m_editingTeamId = team.id;
    setWindowTitle(QStringLiteral("编辑资料"));
    m_nameEdit->setText(team.name);
    m_orgEdit->setText(team.org);
    m_descriptionEdit->setPlainText(team.description);
    (team.requiresApproval ? m_requiresApprovalButton : m_inviteOnlyButton)->setChecked(true);
    m_footerHintLabel->setText(QStringLiteral("加入方式改动只影响新的申请"));
    m_confirmButton->setText(QStringLiteral("保存"));
}

void CreateTeamDialog::handleConfirmClicked()
{
    const QString name = m_nameEdit->text().trimmed();
    if (name.isEmpty()) {
        m_nameEdit->setFocus();
        return;
    }
    const QString org = m_orgEdit->text().trimmed();
    const QString description = m_descriptionEdit->toPlainText().trimmed();
    const bool requiresApproval = m_requiresApprovalButton->isChecked();
    if (m_editingTeamId.isEmpty())
        m_createdTeamId = m_store->createTeam(name, org, description, requiresApproval);
    else
        m_store->updateTeamProfile(m_editingTeamId, name, org, description, requiresApproval);
    accept();
}
