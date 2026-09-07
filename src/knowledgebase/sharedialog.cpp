#include "knowledgebase/sharedialog.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include "style/theme.h"
#include "team/teamstore.h"

namespace
{
// 返回外层的卡片行 widget；textLayout 输出参数是标题/说明文字所在的竖排
// 布局，调用方(团队共享那一行)需要往里面追加"团队下拉"/"只读·可编辑"两行，
// 不通过 layout()->itemAt() 这种脆弱的下标摸底层结构。
QWidget *makeOptionRow(QWidget *parent, QRadioButton *radio, const QString &title, const QString &subtitle,
                       QVBoxLayout **textLayoutOut = nullptr)
{
    auto *row = new QWidget(parent);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace3());
    theme::styleDynamic(row, [row]() {
        row->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    radio->setParent(row);
    layout->addWidget(radio, 0, Qt::AlignTop);
    auto *textColumn = new QWidget(row);
    auto *textLayout = new QVBoxLayout(textColumn);
    textLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(2);
    auto *titleLabel = new QLabel(title, textColumn);
    textLayout->addWidget(titleLabel);
    if (!subtitle.isEmpty()) {
        auto *subtitleLabel = new QLabel(subtitle, textColumn);
        subtitleLabel->setFont(theme::monoFont(9));
        theme::styleDynamic(subtitleLabel, [subtitleLabel]() {
            subtitleLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
        });
        textLayout->addWidget(subtitleLabel);
    }
    layout->addWidget(textColumn, 1);
    if (textLayoutOut != nullptr)
        *textLayoutOut = textLayout;
    return row;
}
} // namespace

ShareDialog::ShareDialog(TeamStore *teamStore, const QString &documentTitle, const KbDocument &current,
                          QWidget *parent)
    : FramelessDialog(parent), m_teamStore(teamStore)
{
    setWindowTitle(QStringLiteral("共享"));
    setFixedWidth(440);

    auto *root = bodyLayout();
    root->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    root->setSpacing(theme::kSpace3());

    auto *docLabel = new QLabel(documentTitle, this);
    docLabel->setFont(theme::monoFont(10));
    theme::styleDynamic(docLabel, [docLabel]() {
        docLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    root->addWidget(docLabel);

    auto *heading = new QLabel(QStringLiteral("共享范围"), this);
    theme::styleDynamic(heading, [heading]() {
        heading->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    root->addWidget(heading);

    m_scopeGroup = new QButtonGroup(this);

    m_privateRadio = new QRadioButton(this);
    auto *privateRow = makeOptionRow(this, m_privateRadio, QStringLiteral("仅自己"), QStringLiteral("只在本人各设备之间同步"));
    m_scopeGroup->addButton(m_privateRadio);
    root->addWidget(privateRow);

    m_teamRadio = new QRadioButton(this);
    QVBoxLayout *teamRowLayout = nullptr;
    auto *teamRow = makeOptionRow(this, m_teamRadio, QStringLiteral("团队共享"),
                                   QStringLiteral("团队成员可见，可选是否允许编辑"), &teamRowLayout);
    m_scopeGroup->addButton(m_teamRadio);
    // 团队下拉 + 只读/可编辑二选一，跟着 teamRow 的说明文字放同一个卡片里。
    m_teamCombo = new QComboBox(teamRow);
    for (const Team &team : m_teamStore->myTeams())
        m_teamCombo->addItem(QStringLiteral("%1 · %2 人").arg(team.name).arg(team.members.size()), team.id);
    teamRowLayout->addWidget(m_teamCombo);
    auto *editableRow = new QWidget(teamRow);
    auto *editableLayout = new QHBoxLayout(editableRow);
    editableLayout->setContentsMargins(0, 0, 0, 0);
    editableLayout->setSpacing(theme::kSpace4());
    auto *editableGroup = new QButtonGroup(editableRow);
    m_readOnlyRadio = new QRadioButton(QStringLiteral("只读"), editableRow);
    m_readOnlyRadio->setChecked(true);
    editableGroup->addButton(m_readOnlyRadio);
    editableLayout->addWidget(m_readOnlyRadio);
    m_editableRadio = new QRadioButton(QStringLiteral("可编辑"), editableRow);
    editableGroup->addButton(m_editableRadio);
    editableLayout->addWidget(m_editableRadio);
    editableLayout->addStretch(1);
    teamRowLayout->addWidget(editableRow);
    root->addWidget(teamRow);

    m_publicRadio = new QRadioButton(this);
    auto *publicRow = makeOptionRow(this, m_publicRadio, QStringLiteral("公开共享"), QStringLiteral("所有人可见，只读"));
    m_scopeGroup->addButton(m_publicRadio);
    root->addWidget(publicRow);

    auto *warningRow = new QWidget(this);
    auto *warningLayout = new QHBoxLayout(warningRow);
    warningLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    warningLayout->setSpacing(theme::kSpace2());
    theme::styleDynamic(warningRow, [warningRow]() {
        warningRow->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *warningLabel =
        new QLabel(QStringLiteral("共享前请确认正文不含主机地址、口令或客户信息——公开共享无法撤回已被他人保存的副本。"),
                   warningRow);
    warningLabel->setWordWrap(true);
    warningLayout->addWidget(warningLabel);
    root->addWidget(warningRow);

    auto *footerRow = new QWidget(this);
    auto *footerLayout = new QHBoxLayout(footerRow);
    footerLayout->setContentsMargins(0, 0, 0, 0);
    footerLayout->setSpacing(theme::kSpace2());
    m_currentScopeLabel = new QLabel(footerRow);
    m_currentScopeLabel->setFont(theme::monoFont(9));
    theme::styleDynamic(m_currentScopeLabel, [this]() {
        m_currentScopeLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    footerLayout->addWidget(m_currentScopeLabel);
    footerLayout->addStretch(1);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), footerRow);
    theme::styleButton(cancelButton, theme::ButtonVariant::Ghost);
    connect(cancelButton, &QPushButton::clicked, this, &ShareDialog::reject);
    footerLayout->addWidget(cancelButton);
    m_confirmButton = new QPushButton(footerRow);
    theme::styleButton(m_confirmButton, theme::ButtonVariant::Primary);
    connect(m_confirmButton, &QPushButton::clicked, this, &ShareDialog::accept);
    footerLayout->addWidget(m_confirmButton);
    root->addWidget(footerRow);

    connect(m_scopeGroup, &QButtonGroup::buttonClicked, this, [this]() {
        refreshTeamFieldsEnabled();
        refreshFooterButtonText();
    });

    // 按当前文档已有的共享状态预选中对应的单选项，重开这个弹窗时不会看起来
    // "又变回默认"。
    static const QString kCurrentScopeText[] = {QStringLiteral("当前：仅自己"), QStringLiteral("当前：团队共享"),
                                                 QStringLiteral("当前：公开共享")};
    switch (current.shareScope) {
    case KbShareScope::Team:
        m_teamRadio->setChecked(true);
        if (const int idx = m_teamCombo->findData(current.sharedTeamId); idx >= 0)
            m_teamCombo->setCurrentIndex(idx);
        (current.sharedEditable ? m_editableRadio : m_readOnlyRadio)->setChecked(true);
        break;
    case KbShareScope::Public:
        m_publicRadio->setChecked(true);
        break;
    case KbShareScope::Private:
    default:
        m_privateRadio->setChecked(true);
        break;
    }
    m_currentScopeLabel->setText(kCurrentScopeText[static_cast<int>(current.shareScope)]);
    refreshTeamFieldsEnabled();
    refreshFooterButtonText();
}

void ShareDialog::refreshTeamFieldsEnabled()
{
    const bool teamSelected = m_teamRadio->isChecked();
    m_teamCombo->setEnabled(teamSelected);
    m_readOnlyRadio->setEnabled(teamSelected);
    m_editableRadio->setEnabled(teamSelected);
}

void ShareDialog::refreshFooterButtonText()
{
    if (m_teamRadio->isChecked())
        m_confirmButton->setText(QStringLiteral("共享到团队"));
    else if (m_publicRadio->isChecked())
        m_confirmButton->setText(QStringLiteral("公开分享"));
    else
        m_confirmButton->setText(QStringLiteral("取消共享"));
}

KbShareScope ShareDialog::selectedScope() const
{
    if (m_teamRadio->isChecked())
        return KbShareScope::Team;
    if (m_publicRadio->isChecked())
        return KbShareScope::Public;
    return KbShareScope::Private;
}

QString ShareDialog::selectedTeamId() const
{
    return m_teamRadio->isChecked() ? m_teamCombo->currentData().toString() : QString();
}

bool ShareDialog::selectedEditable() const
{
    return m_teamRadio->isChecked() && m_editableRadio->isChecked();
}
