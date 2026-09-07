#include "team/teamlistpanel.h"

#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>

#include "style/theme.h"
#include "team/teammodels.h"
#include "team/teamstore.h"

namespace
{
constexpr int kTeamListWidth = 300; // 设计稿(7a "03 团队")第二列的实测宽度，跟 kGroupPanelWidth(236) 不是一回事

QLabel *makeSectionHeading(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("SectionHeading"));
    return label;
}

QLabel *makeTag(const QString &text, const QString &variant, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("tag", variant);
    return label;
}

QLabel *makeMutedMono(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("mono", true);
    label->setProperty("muted", true);
    return label;
}

// 一行可点击的"我的团队"条目——名称+角色 tag 一行，org·人数·共享数一行，
// 选中态左侧 2px accent 竖线 + 浅 accent 底(照抄设计稿"运维一组"那一行)。
// 不用 Q_OBJECT/signals：这个项目里所有匿名命名空间局部类都不走 moc(见
// connectionmanagerview.cpp 原来的 BadgedToolButton)，点击直接调一个
// std::function 回调，跟外面用信号转发是一回事，少一次 moc 处理。
//
// 选中态背景手绘在 paintEvent() 里，不用 setStyleSheet()——这个项目已经踩过
// "裸 QWidget 的 background/border 顺着控件树渗透进没有自己 objectName 的
// 子 widget"这个坑(见 assets/qss/tatoterm-light.qss 顶部注释)，之前这里用
// setStyleSheet() 画选中底色，topRow/muted 标签这些子控件各自也会被渗透出
// 一份背景，看起来像好几层叠加的选中框，而不是一整块。手绘背景只画在这个
// widget 自己身上，子控件保持透明，效果上跟 FilterRow/TabItem 的做法一致。
class TeamRowWidget : public QWidget
{
public:
    TeamRowWidget(const Team &team, bool selected, QWidget *parent) : QWidget(parent), m_selected(selected)
    {
        setCursor(Qt::PointingHandCursor);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
        layout->setSpacing(4);

        auto *topRow = new QWidget(this);
        auto *topLayout = new QHBoxLayout(topRow);
        topLayout->setContentsMargins(0, 0, 0, 0);
        topLayout->setSpacing(theme::kSpace2());
        auto *nameLabel = new QLabel(team.name, topRow);
        QFont nameFont = nameLabel->font();
        nameFont.setBold(true);
        nameFont.setPointSize(nameFont.pointSize() + 1);
        nameLabel->setFont(nameFont);
        topLayout->addWidget(nameLabel);
        topLayout->addStretch(1);
        topLayout->addWidget(team.myRole == TeamRole::Admin
                                  ? makeTag(QStringLiteral("管理员"), QStringLiteral("accent"), topRow)
                                  : makeTag(QStringLiteral("成员"), QStringLiteral("neutral"), topRow));
        layout->addWidget(topRow);

        layout->addWidget(makeMutedMono(
            QStringLiteral("%1 · %2 人 · %3 篇共享").arg(team.org).arg(team.memberCount).arg(team.sharedDocCount),
            this));
    }

    std::function<void()> onClick;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (m_selected) {
            QPainter painter(this);
            QColor tint = theme::accent();
            tint.setAlpha(31); // ~12%，仿设计稿"我的团队"选中行的浅 accent 底
            painter.fillRect(rect(), tint);
            painter.fillRect(QRect(0, 0, 2, height()), theme::accent());
        }
        QWidget::paintEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
        QWidget::mousePressEvent(event);
    }

private:
    bool m_selected = false;
};

QFrame *makeDivider(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    theme::styleDynamic(line, [line]() {
        line->setStyleSheet(
            QStringLiteral("background: %1; max-height: 1px; border: none;").arg(theme::cssRgba(theme::dividerColor())));
    });
    return line;
}
} // namespace

TeamListPanel::TeamListPanel(TeamStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    setFixedWidth(kTeamListWidth);
    setAttribute(Qt::WA_StyledBackground, true);
    // 不借用 #GroupPanel 的 objectName——那条 QSS 规则里 min/max-width 写死
    // 236px(见 assets/qss/tatoterm-light.qss)，会把这里设的 300px 覆盖掉，
    // 边框改成手写 theme::styleDynamic，其余分节标题(#SectionHeading)是
    // 全局规则，不挂靠具体 objectName，天然就能生效。
    theme::styleDynamic(this, [this]() {
        setStyleSheet(QStringLiteral("border-right: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *headerWrap = new QWidget(this);
    headerWrap->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(headerWrap, [headerWrap]() {
        headerWrap->setStyleSheet(
            QStringLiteral("border-bottom: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *headerLayout = new QVBoxLayout(headerWrap);
    headerLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    headerLayout->setSpacing(theme::kSpace2());

    m_searchEdit = new QLineEdit(headerWrap);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索团队"));
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &) { rebuildRows(); });
    headerLayout->addWidget(m_searchEdit);

    auto *createButton = new QPushButton(QStringLiteral("创建团队"), headerWrap);
    theme::styleButton(createButton, theme::ButtonVariant::Primary);
    connect(createButton, &QPushButton::clicked, this, &TeamListPanel::createTeamRequested);
    headerLayout->addWidget(createButton);

    outer->addWidget(headerWrap);

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    auto *rowsHost = new QWidget();
    m_rowsLayout = new QVBoxLayout(rowsHost);
    m_rowsLayout->setContentsMargins(0, 0, 0, 0);
    m_rowsLayout->setSpacing(0);
    m_rowsLayout->addStretch(1);
    scrollArea->setWidget(rowsHost);
    outer->addWidget(scrollArea, 1);

    rebuildRows();
}

void TeamListPanel::reload()
{
    rebuildRows();
}

void TeamListPanel::rebuildRows()
{
    while (m_rowsLayout->count() > 1) {
        QLayoutItem *item = m_rowsLayout->takeAt(0);
        delete item->widget();
        delete item;
    }

    const QVector<Team> myTeams = m_store->myTeams();
    m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeSectionHeading(QStringLiteral("我的团队"), this));
    for (const Team &team : myTeams) {
        auto *row = new TeamRowWidget(team, team.id == m_selectedTeamId, this);
        const QString teamId = team.id;
        row->onClick = [this, teamId]() {
            m_selectedTeamId = teamId;
            emit teamSelected(teamId);
            // 不能在这里直接调 rebuildRows()——这个回调是从 row 自己的
            // mousePressEvent() 里同步调用的，rebuildRows() 会把 row 这个
            // widget 整个 delete 掉，回到 mousePressEvent() 之后那句
            // QWidget::mousePressEvent(event) 就是对着一个已经被删掉的
            // this 调用，直接崩溃。singleShot(0, ...) 把重建挪到当前事件
            // 处理完、回到事件循环之后再做，这时候 row 的 mousePressEvent()
            // 早就走完了，删它不会有问题。
            QTimer::singleShot(0, this, &TeamListPanel::rebuildRows);
        };
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, row);
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeDivider(this));
    }

    const QString keyword = m_searchEdit->text().trimmed();
    if (!keyword.isEmpty()) {
        const QVector<Team> results = m_store->searchTeams(keyword);
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1,
                                    makeSectionHeading(QStringLiteral("搜索结果 · %1").arg(keyword), this));
        for (const Team &team : results) {
            auto *row = new QWidget(this);
            auto *rowLayout = new QHBoxLayout(row);
            rowLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
            rowLayout->setSpacing(theme::kSpace2());

            auto *textCol = new QWidget(row);
            auto *textLayout = new QVBoxLayout(textCol);
            textLayout->setContentsMargins(0, 0, 0, 0);
            textLayout->setSpacing(3);
            textLayout->addWidget(new QLabel(team.name, textCol));
            textLayout->addWidget(makeMutedMono(QStringLiteral("%1 · %2 人").arg(team.org).arg(team.memberCount), textCol));
            rowLayout->addWidget(textCol, 1);

            if (m_store->hasPendingJoinRequest(team.id)) {
                auto *pendingLabel = new QLabel(QStringLiteral("申请中"), row);
                pendingLabel->setProperty("accentText", true);
                rowLayout->addWidget(pendingLabel);
            } else {
                auto *joinButton = new QPushButton(QStringLiteral("申请加入"), row);
                theme::styleButton(joinButton, theme::ButtonVariant::Secondary);
                const QString teamId = team.id;
                connect(joinButton, &QPushButton::clicked, this, [this, teamId]() { emit joinRequested(teamId); });
                rowLayout->addWidget(joinButton);
            }

            m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, row);
            m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, makeDivider(this));
        }
    }
}
