#include "team/invitemembersdialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <optional>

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

// 可点掉的邮箱 chip——点一下从待邀请列表移除，仿知识库标签 chip 的展示
// (QLabel + property "tag")，只是这里多了个"点了会消失"的行为，用
// std::function 回调而不是信号(跟本文件其它匿名局部类同一个理由：不走 moc)。
class RemovableTagLabel : public QLabel
{
public:
    RemovableTagLabel(const QString &text, QWidget *parent) : QLabel(text, parent)
    {
        setProperty("tag", QStringLiteral("accent"));
        setCursor(Qt::PointingHandCursor);
        setToolTip(QStringLiteral("点击移除"));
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

InviteMembersDialog::InviteMembersDialog(TeamStore *store, const QString &teamId, QWidget *parent)
    : FramelessDialog(parent), m_store(store), m_teamId(teamId)
{
    const std::optional<Team> team = store->findTeam(teamId);
    setWindowTitle(team ? QStringLiteral("邀请成员 · %1").arg(team->name) : QStringLiteral("邀请成员"));
    setFixedWidth(420);

    auto *root = bodyLayout(); // 0 边距——正文/底栏各自管内边距，footer 分隔线顶到卡片边缘

    auto *body = new QWidget(this);
    auto *formLayout = new QVBoxLayout(body);
    formLayout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    formLayout->setSpacing(theme::kSpace3());

    auto *emailBox = new QWidget(body);
    emailBox->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(emailBox, [emailBox]() {
        emailBox->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *emailBoxLayout = new QHBoxLayout(emailBox);
    emailBoxLayout->setContentsMargins(theme::kSpace2(), theme::kSpace2(), theme::kSpace2(), theme::kSpace2());
    emailBoxLayout->setSpacing(theme::kSpace1());
    m_tagsRow = new QWidget(emailBox);
    m_tagsLayout = new QHBoxLayout(m_tagsRow);
    m_tagsLayout->setContentsMargins(0, 0, 0, 0);
    m_tagsLayout->setSpacing(theme::kSpace1());
    emailBoxLayout->addWidget(m_tagsRow);
    m_emailEdit = new QLineEdit(emailBox);
    m_emailEdit->setPlaceholderText(QStringLiteral("回车添加下一个…"));
    m_emailEdit->setFrame(false);
    connect(m_emailEdit, &QLineEdit::returnPressed, this, &InviteMembersDialog::handleEmailEditingFinished);
    emailBoxLayout->addWidget(m_emailEdit, 1);
    formLayout->addWidget(fieldRow(QStringLiteral("邮箱地址"), emailBox, body));
    rebuildTagsRow();

    m_noteEdit = new QLineEdit(body);
    m_noteEdit->setPlaceholderText(QStringLiteral("一句话说明来意"));
    formLayout->addWidget(fieldRow(QStringLiteral("附言（可选）"), m_noteEdit, body));

    auto *hintBar = new QWidget(body);
    hintBar->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(hintBar, [hintBar]() {
        hintBar->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *hintLayout = new QHBoxLayout(hintBar);
    hintLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    auto *hintLabel = new QLabel(QStringLiteral("邮箱未注册时，服务端发注册邀请邮件；对方注册后邀请自动出现在其消息中心。"), hintBar);
    hintLabel->setWordWrap(true);
    hintLayout->addWidget(hintLabel);
    formLayout->addWidget(hintBar);

    root->addWidget(body);

    auto *footer = new QWidget(this);
    footer->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(footer, [footer]() {
        footer->setStyleSheet(QStringLiteral("border-top: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    footerLayout->setSpacing(theme::kSpace2());
    m_countLabel = makeCaption(QStringLiteral("0 个地址"), footer);
    footerLayout->addWidget(m_countLabel);
    footerLayout->addStretch(1);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), footer);
    theme::styleButton(cancelButton, theme::ButtonVariant::Ghost);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    footerLayout->addWidget(cancelButton);
    auto *sendButton = new QPushButton(QStringLiteral("发送邀请"), footer);
    theme::styleButton(sendButton, theme::ButtonVariant::Primary);
    connect(sendButton, &QPushButton::clicked, this, &InviteMembersDialog::handleSendClicked);
    footerLayout->addWidget(sendButton);
    root->addWidget(footer);
}

void InviteMembersDialog::handleEmailEditingFinished()
{
    const QString email = m_emailEdit->text().trimmed();
    if (email.isEmpty())
        return;
    addEmail(email);
    m_emailEdit->clear();
}

void InviteMembersDialog::addEmail(const QString &email)
{
    if (m_pendingEmails.contains(email, Qt::CaseInsensitive))
        return;
    m_pendingEmails << email;
    rebuildTagsRow();
}

void InviteMembersDialog::rebuildTagsRow()
{
    qDeleteAll(m_tagsRow->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly));
    for (const QString &email : std::as_const(m_pendingEmails)) {
        auto *chip = new RemovableTagLabel(email + QStringLiteral(" ✕"), m_tagsRow);
        // 不能在这里直接调 rebuildTagsRow()——这个回调是从 chip 自己的
        // mousePressEvent() 里同步调用的，rebuildTagsRow() 会把 chip 整个
        // qDeleteAll() 掉，回到 mousePressEvent() 剩下那句
        // QLabel::mousePressEvent(event) 就是对着已删除对象操作，直接崩溃
        // (同一个坑见 teamlistpanel.cpp 点团队名那处的详细注释)。
        chip->onClick = [this, email]() {
            m_pendingEmails.removeAll(email);
            QTimer::singleShot(0, this, &InviteMembersDialog::rebuildTagsRow);
        };
        m_tagsLayout->addWidget(chip);
    }
    if (m_countLabel)
        m_countLabel->setText(QStringLiteral("%1 个地址").arg(static_cast<int>(m_pendingEmails.size())));
}

void InviteMembersDialog::handleSendClicked()
{
    if (!m_emailEdit->text().trimmed().isEmpty())
        handleEmailEditingFinished();
    if (m_pendingEmails.isEmpty()) {
        m_emailEdit->setFocus();
        return;
    }
    m_store->inviteMembers(m_teamId, m_pendingEmails, m_noteEdit->text().trimmed());
    accept();
}
