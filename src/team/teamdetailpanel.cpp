#include "team/teamdetailpanel.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <optional>

#include "messages/messagestore.h"
#include "style/osicons.h"
#include "style/theme.h"
#include "team/createteamdialog.h"
#include "team/invitemembersdialog.h"
#include "team/teammodels.h"
#include "team/teamstore.h"

namespace
{
// 局部可点击文字——跟 teamlistpanel.cpp/messagerowwidget.cpp 同一个套路，
// std::function 回调代替信号，匿名命名空间局部类不用走 moc。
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

QLabel *makeTag(const QString &text, const QString &variant, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("tag", variant);
    return label;
}

QString avatarInitials(const QString &teamName)
{
    return teamName.left(2);
}

QString memberInitials(const QString &name, const QString &email)
{
    // QString::left() 请求长度超过实际长度时自动截到整串，不需要额外 qMin()
    // (email 单字符/短字符串场景不会越界)。
    const QString source = name.isEmpty() ? email : name;
    return source.left(name.isEmpty() ? 1 : 2).toUpper();
}
} // namespace

TeamDetailPanel::TeamDetailPanel(TeamStore *teamStore, MessageStore *messageStore, QWidget *parent)
    : QWidget(parent), m_teamStore(teamStore), m_messageStore(messageStore)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 空态：没有选中任何团队 ----
    m_emptyState = new QWidget(this);
    auto *emptyLayout = new QVBoxLayout(m_emptyState);
    emptyLayout->addStretch(1);
    auto *emptyLabel = new QLabel(tr("从左侧选择一个团队查看详情"), m_emptyState);
    emptyLabel->setAlignment(Qt::AlignCenter);
    emptyLabel->setProperty("muted", true);
    emptyLayout->addWidget(emptyLabel);
    emptyLayout->addStretch(1);
    root->addWidget(m_emptyState);

    // ---- 详情内容 ----
    m_content = new QWidget(this);
    auto *contentLayout = new QVBoxLayout(m_content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    auto *headerRow = new QWidget(m_content);
    auto *headerLayout = new QHBoxLayout(headerRow);
    headerLayout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    headerLayout->setSpacing(theme::kSpace4());

    m_avatarLabel = new QLabel(headerRow);
    m_avatarLabel->setFixedSize(52, 52);
    m_avatarLabel->setAlignment(Qt::AlignCenter);
    theme::styleDynamic(m_avatarLabel, [this]() {
        m_avatarLabel->setStyleSheet(QStringLiteral("background: %1; color: #f2f2f3; font-weight: 600; font-size: 18px;")
                                          .arg(theme::accent900().name()));
    });
    headerLayout->addWidget(m_avatarLabel);

    auto *infoColumn = new QWidget(headerRow);
    auto *infoLayout = new QVBoxLayout(infoColumn);
    infoLayout->setContentsMargins(0, 0, 0, 0);
    infoLayout->setSpacing(4);
    auto *nameRow = new QWidget(infoColumn);
    auto *nameRowLayout = new QHBoxLayout(nameRow);
    nameRowLayout->setContentsMargins(0, 0, 0, 0);
    nameRowLayout->setSpacing(theme::kSpace2());
    m_nameLabel = new QLabel(nameRow);
    m_nameLabel->setFont(theme::headingFont(26));
    nameRowLayout->addWidget(m_nameLabel);
    m_roleTagLabel = makeTag(QString(), QStringLiteral("accent"), nameRow);
    nameRowLayout->addWidget(m_roleTagLabel);
    nameRowLayout->addStretch(1);
    infoLayout->addWidget(nameRow);
    m_metaLabel = new QLabel(infoColumn);
    m_metaLabel->setProperty("mono", true);
    m_metaLabel->setProperty("muted", true);
    infoLayout->addWidget(m_metaLabel);
    m_descriptionLabel = new QLabel(infoColumn);
    m_descriptionLabel->setWordWrap(true);
    infoLayout->addWidget(m_descriptionLabel);
    headerLayout->addWidget(infoColumn, 1);

    auto *headerButtons = new QWidget(headerRow);
    auto *headerButtonsLayout = new QHBoxLayout(headerButtons);
    headerButtonsLayout->setContentsMargins(0, 0, 0, 0);
    headerButtonsLayout->setSpacing(theme::kSpace2());
    auto *editButton = new QPushButton(tr("编辑资料"), headerButtons);
    theme::styleButton(editButton, theme::ButtonVariant::Secondary);
    connect(editButton, &QPushButton::clicked, this, [this]() {
        const std::optional<Team> team = m_teamId.isEmpty() ? std::nullopt : m_teamStore->findTeam(m_teamId);
        if (!team || team->myRole != TeamRole::Admin)
            return; // 非管理员看不到有效的团队可编辑，按钮此时应当也没意义
        CreateTeamDialog dialog(m_teamStore, this);
        dialog.setEditingTeam(*team);
        dialog.exec();
    });
    headerButtonsLayout->addWidget(editButton);
    auto *inviteButton = new QPushButton(tr("邀请成员"), headerButtons);
    theme::styleButton(inviteButton, theme::ButtonVariant::Primary);
    connect(inviteButton, &QPushButton::clicked, this, [this]() {
        if (m_teamId.isEmpty())
            return;
        auto *dialog = new InviteMembersDialog(m_teamStore, m_teamId, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    headerButtonsLayout->addWidget(inviteButton);
    headerLayout->addWidget(headerButtons, 0, Qt::AlignTop);
    contentLayout->addWidget(headerRow);

    // ---- 待处理申请条幅 ----
    m_pendingBanner = new QWidget(m_content);
    m_pendingBanner->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(m_pendingBanner, [this]() {
        QColor tint = theme::accent();
        tint.setAlpha(26); // ~10%
        m_pendingBanner->setStyleSheet(
            QStringLiteral("border-bottom: 1px solid %1; background: %2;")
                .arg(theme::cssRgba(theme::dividerColor()), theme::cssRgba(tint)));
    });
    auto *pendingLayout = new QHBoxLayout(m_pendingBanner);
    pendingLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    pendingLayout->setSpacing(theme::kSpace3());
    m_pendingBannerLabel = new QLabel(m_pendingBanner);
    m_pendingBannerLabel->setProperty("mono", true);
    m_pendingBannerLabel->setProperty("accentText", true);
    pendingLayout->addWidget(m_pendingBannerLabel);
    pendingLayout->addStretch(1);
    auto *pendingLink = new ClickableLabel(tr("在消息中处理 ▸"), m_pendingBanner);
    pendingLink->onClick = [this]() { emit openMessageCenterRequested(); };
    pendingLayout->addWidget(pendingLink);
    contentLayout->addWidget(m_pendingBanner);

    // ---- 成员表格 ----
    m_memberTable = new QTableWidget(0, 5, m_content);
    m_memberTable->setHorizontalHeaderLabels(
        {tr("成员"), tr("邮箱"), tr("角色"), tr("加入时间"), tr("操作")});
    m_memberTable->horizontalHeader()->setStretchLastSection(false);
    m_memberTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_memberTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_memberTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_memberTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_memberTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    m_memberTable->setColumnWidth(2, 90);
    m_memberTable->setColumnWidth(3, 110);
    m_memberTable->setColumnWidth(4, 70);
    m_memberTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_memberTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_memberTable->verticalHeader()->setVisible(false);
    contentLayout->addWidget(m_memberTable, 1);

    // ---- 底部：人数 + 解散/退出团队 ----
    auto *footerRow = new QWidget(m_content);
    footerRow->setFixedHeight(theme::kStatusBarHeight);
    auto *footerLayout = new QHBoxLayout(footerRow);
    footerLayout->setContentsMargins(theme::kSpace4(), 0, theme::kSpace4(), 0);
    footerLayout->setSpacing(theme::kSpace3());
    m_footerCountLabel = new QLabel(footerRow);
    m_footerCountLabel->setProperty("mono", true);
    m_footerCountLabel->setProperty("muted", true);
    footerLayout->addWidget(m_footerCountLabel);
    footerLayout->addStretch(1);
    m_footerActionButton = new QPushButton(footerRow);
    // 破坏性操作，但要有"这是个按钮"的可见形态——之前是一行强调色文字，
    // 用户根本没意识到可以点。Secondary 有边框，再加一枚垃圾桶图标。
    theme::styleButton(m_footerActionButton, theme::ButtonVariant::Secondary);
    m_footerActionButton->setIcon(
        osicons::tintedResource(QStringLiteral(":/icons/trash.svg"), theme::text(), 14));
    m_footerActionButton->setCursor(Qt::PointingHandCursor);
    connect(m_footerActionButton, &QPushButton::clicked, this, [this]() {
        if (m_footerAction)
            m_footerAction();
    });
    footerLayout->addWidget(m_footerActionButton);
    contentLayout->addWidget(footerRow);

    root->addWidget(m_content);

    connect(m_teamStore, &TeamStore::teamsChanged, this, &TeamDetailPanel::reload);
    connect(m_messageStore, &MessageStore::messagesChanged, this, &TeamDetailPanel::reload);

    setTeam(QString());
}

void TeamDetailPanel::setTeam(const QString &teamId)
{
    m_teamId = teamId;
    reload();
}

void TeamDetailPanel::reload()
{
    const std::optional<Team> teamOpt = m_teamId.isEmpty() ? std::nullopt : m_teamStore->findTeam(m_teamId);
    const bool hasTeam = teamOpt.has_value();
    m_emptyState->setVisible(!hasTeam);
    m_content->setVisible(hasTeam);
    if (!hasTeam)
        return;

    const Team &team = *teamOpt;
    const bool isAdmin = team.myRole == TeamRole::Admin;

    m_avatarLabel->setText(avatarInitials(team.name));
    m_nameLabel->setText(team.name);
    m_roleTagLabel->setText(isAdmin ? tr("管理员") : tr("成员"));
    m_roleTagLabel->setProperty("tag", isAdmin ? QStringLiteral("accent") : QStringLiteral("neutral"));
    m_roleTagLabel->style()->unpolish(m_roleTagLabel);
    m_roleTagLabel->style()->polish(m_roleTagLabel);
    m_metaLabel->setText(tr("%1 · %2 人 · 创建于 %3")
                              .arg(team.org)
                              .arg(team.memberCount)
                              .arg(QDateTime::fromMSecsSinceEpoch(team.createdAt).toString(QStringLiteral("yyyy-MM-dd"))));
    m_descriptionLabel->setText(team.description);

    const int pendingApplies = m_messageStore ? m_messageStore->pendingApplyCount(team.id) : 0;
    m_pendingBanner->setVisible(pendingApplies > 0);
    m_pendingBannerLabel->setText(tr("待处理申请 %1").arg(pendingApplies));

    int pendingInviteCount = 0;
    for (const TeamMember &m : team.members) {
        if (m.status == MemberStatus::PendingInvite)
            ++pendingInviteCount;
    }
    m_footerCountLabel->setText(tr("%1 人 · %2 人待接受")
                                     .arg(static_cast<int>(team.members.size()) - pendingInviteCount)
                                     .arg(pendingInviteCount));

    m_footerActionButton->setText(isAdmin ? tr("解散团队") : tr("退出团队"));
    m_footerActionButton->setToolTip(isAdmin ? tr("解散这个团队（不可恢复）") : tr("退出这个团队"));
    const QString teamId = team.id;
    const int sharedDocCount = team.sharedDocCount;
    m_footerAction = [this, teamId, isAdmin, sharedDocCount]() {
        if (isAdmin) {
            const auto reply = QMessageBox::question(
                this, tr("解散团队"),
                tr("解散后 %1 篇共享文档将全部失去访问，且无法恢复，确定要解散这个团队吗？").arg(sharedDocCount),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (reply == QMessageBox::Yes)
                m_teamStore->dissolveTeam(teamId);
        } else {
            const auto reply =
                QMessageBox::question(this, tr("退出团队"), tr("退出后将无法访问这个团队共享的文档，确定要退出吗？"),
                                       QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (reply == QMessageBox::Yes)
                m_teamStore->leaveTeam(teamId);
        }
    };

    rebuildMemberTable();
}

void TeamDetailPanel::rebuildMemberTable()
{
    const std::optional<Team> teamOpt = m_teamStore->findTeam(m_teamId);
    if (!teamOpt)
        return;
    const Team &team = *teamOpt;
    const bool isAdmin = team.myRole == TeamRole::Admin;
    const QString myEmail = TeamStore::currentUserEmail();
    const QString teamId = team.id;

    m_memberTable->setRowCount(team.members.size());
    for (int row = 0; row < team.members.size(); ++row) {
        const TeamMember &member = team.members.at(row);
        const bool isSelf = member.email.compare(myEmail, Qt::CaseInsensitive) == 0;
        const bool pendingInvite = member.status == MemberStatus::PendingInvite;

        auto *nameCell = new QWidget(m_memberTable);
        auto *nameCellLayout = new QHBoxLayout(nameCell);
        nameCellLayout->setContentsMargins(theme::kSpace2(), 0, theme::kSpace2(), 0);
        nameCellLayout->setSpacing(theme::kSpace2());
        auto *avatar = new QLabel(nameCell);
        avatar->setFixedSize(22, 22);
        avatar->setAlignment(Qt::AlignCenter);
        avatar->setText(memberInitials(member.name, member.email));
        if (pendingInvite) {
            avatar->setText(QStringLiteral("?"));
            theme::styleDynamic(avatar, [avatar]() {
                avatar->setStyleSheet(QStringLiteral("border: 1px dashed %1;").arg(theme::cssRgba(theme::dividerColor())));
            });
        } else {
            theme::styleDynamic(avatar, [avatar]() {
                avatar->setStyleSheet(QStringLiteral("background: %1; color: #f2f2f3;").arg(theme::neutral500().name()));
            });
        }
        nameCellLayout->addWidget(avatar);
        auto *nameLabel = new QLabel(pendingInvite ? member.email : member.name, nameCell);
        nameCellLayout->addWidget(nameLabel);
        if (isSelf) {
            auto *meTag = makeTag(tr("我"), QStringLiteral("neutral"), nameCell);
            nameCellLayout->addWidget(meTag);
        }
        nameCellLayout->addStretch(1);
        m_memberTable->setCellWidget(row, 0, nameCell);

        m_memberTable->setItem(row, 1, new QTableWidgetItem(pendingInvite ? QStringLiteral("—") : member.email));

        if (member.role == TeamRole::Admin) {
            auto *roleTag = makeTag(tr("管理员"), QStringLiteral("accent"), m_memberTable);
            m_memberTable->setCellWidget(row, 2, roleTag);
        } else if (pendingInvite) {
            auto *roleTag = makeTag(tr("待接受"), QStringLiteral("outline"), m_memberTable);
            m_memberTable->setCellWidget(row, 2, roleTag);
        } else {
            m_memberTable->setItem(row, 2, new QTableWidgetItem(tr("成员")));
        }

        if (pendingInvite) {
            const qint64 days = (QDateTime::currentMSecsSinceEpoch() - member.joinedAt) / (24 * 3600 * 1000);
            m_memberTable->setItem(row, 3, new QTableWidgetItem(tr("已邀请 %1 天").arg(qMax<qint64>(0, days))));
        } else {
            m_memberTable->setItem(
                row, 3, new QTableWidgetItem(QDateTime::fromMSecsSinceEpoch(member.joinedAt).toString(QStringLiteral("yyyy-MM-dd"))));
        }

        const QString email = member.email;
        if (isSelf) {
            auto *dash = new QLabel(QStringLiteral("—"), m_memberTable);
            dash->setAlignment(Qt::AlignCenter);
            dash->setProperty("muted", true);
            m_memberTable->setCellWidget(row, 4, dash);
        } else if (pendingInvite) {
            auto *withdraw = new ClickableLabel(tr("撤回"), m_memberTable);
            withdraw->setAlignment(Qt::AlignCenter);
            // removeMember() 会同步 emit teamsChanged() -> reload() ->
            // rebuildMemberTable()，把这个单元格 widget 自己删掉——这个回调
            // 正是从它自己的 mousePressEvent() 里同步调用的，删完再往下走到
            // QLabel::mousePressEvent(event) 就是对已删除对象操作，直接崩溃
            // (跟 teamlistpanel.cpp 点团队名崩溃是同一个坑)。singleShot(0,...)
            // 把真正的store 变更挪到当前事件处理完之后。
            withdraw->onClick = [this, teamId, email]() {
                QTimer::singleShot(0, this, [this, teamId, email]() { m_teamStore->removeMember(teamId, email); });
            };
            m_memberTable->setCellWidget(row, 4, withdraw);
        } else if (isAdmin) {
            auto *remove = new ClickableLabel(tr("移除"), m_memberTable);
            remove->setAlignment(Qt::AlignCenter);
            remove->onClick = [this, teamId, email]() {
                const auto reply = QMessageBox::question(this, tr("移除成员"),
                                                           tr("确定要把这位成员移出团队吗？"),
                                                           QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                // QMessageBox::question() 是模态阻塞调用，不会在这期间删掉
                // 任何东西，真正有风险的是下面这行触发的 rebuildMemberTable()
                // ——原因同上面 withdraw 的注释，一样要 defer。
                if (reply == QMessageBox::Yes)
                    QTimer::singleShot(0, this, [this, teamId, email]() { m_teamStore->removeMember(teamId, email); });
            };
            m_memberTable->setCellWidget(row, 4, remove);
        } else {
            m_memberTable->setCellWidget(row, 4, new QWidget(m_memberTable));
        }
    }
}
