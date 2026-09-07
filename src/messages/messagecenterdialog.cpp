#include "messages/messagecenterdialog.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

#include "messages/messagerowwidget.h"
#include "messages/messagestore.h"
#include "style/theme.h"
#include "team/teamstore.h"

namespace
{
// 跟 team/teamlistpanel.cpp 的 ClickableLabel/TeamRowWidget 同一个套路——
// 局部一次性用的可点击文字，用 std::function 回调而不是信号，省一次 moc。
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

MessageCenterDialog::MessageCenterDialog(MessageStore *messageStore, TeamStore *teamStore, QWidget *parent)
    : FramelessDialog(parent), m_messageStore(messageStore), m_teamStore(teamStore)
{
    setWindowTitle(QStringLiteral("消息"));
    setFixedWidth(720);
    setFixedHeight(600);

    auto *root = bodyLayout();
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 头部：未读数 + 全部标为已读(✕关闭已经在 FramelessDialog 自己的
    // 标题栏里，这里不用再画一个) ----
    auto *headerRow = new QWidget(this);
    auto *headerLayout = new QHBoxLayout(headerRow);
    headerLayout->setContentsMargins(theme::kSpace3(), theme::kSpace2(), theme::kSpace3(), theme::kSpace2());
    headerLayout->setSpacing(theme::kSpace3());
    m_unreadLabel = new QLabel(headerRow);
    m_unreadLabel->setProperty("mono", true);
    m_unreadLabel->setProperty("accentText", true);
    headerLayout->addWidget(m_unreadLabel);
    headerLayout->addStretch(1);
    auto *markAllReadLabel = new ClickableLabel(QStringLiteral("全部标为已读"), headerRow);
    markAllReadLabel->onClick = [this]() { m_messageStore->markAllRead(); };
    headerLayout->addWidget(markAllReadLabel);
    root->addWidget(headerRow);

    // ---- 搜索 + 5 段分类筛选 ----
    auto *filterRow = new QWidget(this);
    auto *filterLayout = new QHBoxLayout(filterRow);
    filterLayout->setContentsMargins(theme::kSpace3(), theme::kSpace2(), theme::kSpace3(), theme::kSpace2());
    filterLayout->setSpacing(theme::kSpace2());
    m_searchEdit = new QLineEdit(filterRow);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索消息"));
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &) { rebuildRows(); });
    filterLayout->addWidget(m_searchEdit, 1);

    auto *segmented = new QWidget(filterRow);
    segmented->setObjectName(QStringLiteral("Segmented"));
    auto *segmentedLayout = new QHBoxLayout(segmented);
    segmentedLayout->setContentsMargins(0, 0, 0, 0);
    segmentedLayout->setSpacing(0);
    m_filterGroup = new QButtonGroup(this);
    m_filterGroup->setExclusive(true);
    struct FilterOption
    {
        QString label;
        int id; // 0=全部，其余对应 MessageCategory 的枚举值+1
    };
    static const FilterOption options[] = {
        {QStringLiteral("全部"), 0},
        {QStringLiteral("邀请"), 1},
        {QStringLiteral("申请"), 2},
        {QStringLiteral("共享"), 3},
        {QStringLiteral("系统"), 4},
    };
    for (const FilterOption &opt : options) {
        auto *button = new QToolButton(segmented);
        button->setText(opt.label);
        button->setCheckable(true);
        button->setChecked(opt.id == 0);
        m_filterGroup->addButton(button, opt.id);
        segmentedLayout->addWidget(button);
    }
    connect(m_filterGroup, &QButtonGroup::idClicked, this, [this](int id) {
        m_showAll = id == 0;
        if (!m_showAll)
            m_currentFilter = static_cast<MessageCategory>(id - 1);
        rebuildRows();
    });
    filterLayout->addWidget(segmented);
    root->addWidget(filterRow);

    auto *topDivider = new QFrame(this);
    topDivider->setFrameShape(QFrame::HLine);
    theme::styleDynamic(topDivider, [topDivider]() {
        topDivider->setStyleSheet(
            QStringLiteral("background: %1; max-height: 1px; border: none;").arg(theme::cssRgba(theme::dividerColor())));
    });
    root->addWidget(topDivider);

    // ---- 消息列表 ----
    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    auto *rowsHost = new QWidget();
    m_rowsLayout = new QVBoxLayout(rowsHost);
    m_rowsLayout->setContentsMargins(0, 0, 0, 0);
    m_rowsLayout->setSpacing(0);
    m_rowsLayout->addStretch(1);
    scrollArea->setWidget(rowsHost);
    root->addWidget(scrollArea, 1);

    // ---- 底部：条数 · 保留 90 天 · 清空已读 ----
    auto *footerRow = new QWidget(this);
    footerRow->setFixedHeight(theme::kStatusBarHeight);
    auto *footerLayout = new QHBoxLayout(footerRow);
    footerLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    footerLayout->setSpacing(theme::kSpace3());
    m_footerCountLabel = new QLabel(footerRow);
    m_footerCountLabel->setProperty("mono", true);
    m_footerCountLabel->setProperty("muted", true);
    footerLayout->addWidget(m_footerCountLabel);
    auto *retentionLabel = new QLabel(QStringLiteral("保留 90 天"), footerRow);
    retentionLabel->setProperty("mono", true);
    retentionLabel->setProperty("muted", true);
    footerLayout->addWidget(retentionLabel);
    footerLayout->addStretch(1);
    auto *clearReadLabel = new ClickableLabel(QStringLiteral("清空已读"), footerRow);
    clearReadLabel->onClick = [this]() { m_messageStore->clearRead(); };
    footerLayout->addWidget(clearReadLabel);
    root->addWidget(footerRow);

    // 不能直接同步调 rebuildRows()——这个信号很可能是从某一行自己的
    // mousePressEvent()/按钮 clicked() 里触发的(比如点开未读消息调
    // markRead()，或者接受邀请/同意申请)，rebuildRows() 会把当前正在处理
    // 点击事件的那个 MessageRowWidget 整个 delete 掉，回到该 widget 自己的
    // 事件处理函数时就是对着已删除对象操作，直接崩溃。singleShot(0, ...)
    // 把重建挪到当前事件处理完、回到事件循环之后再做。
    connect(m_messageStore, &MessageStore::messagesChanged, this, [this]() {
        QTimer::singleShot(0, this, [this]() {
            rebuildRows();
            updateHeader();
        });
    });

    rebuildRows();
    updateHeader();
}

void MessageCenterDialog::updateHeader()
{
    m_unreadLabel->setText(QStringLiteral("%1 条未读").arg(m_messageStore->unreadCount()));
    m_footerCountLabel->setText(QStringLiteral("%1 条").arg(static_cast<int>(m_messageStore->all().size())));
}

void MessageCenterDialog::rebuildRows()
{
    while (m_rowsLayout->count() > 1) {
        QLayoutItem *item = m_rowsLayout->takeAt(0);
        delete item->widget();
        delete item;
    }

    QVector<Message> messages = m_showAll ? m_messageStore->all() : m_messageStore->byCategory(m_currentFilter);
    std::sort(messages.begin(), messages.end(),
              [](const Message &a, const Message &b) { return a.timestamp > b.timestamp; });

    const QString keyword = m_searchEdit->text().trimmed();
    for (const Message &message : std::as_const(messages)) {
        if (!keyword.isEmpty() && !message.title.contains(keyword, Qt::CaseInsensitive) &&
            !message.body.contains(keyword, Qt::CaseInsensitive))
            continue;

        auto *row = new MessageRowWidget(message, m_messageStore, this);
        connect(row, &MessageRowWidget::openUpgradeRequested, this, &MessageCenterDialog::openUpgradeRequested);
        connect(row, &MessageRowWidget::openKbDocumentRequested, this, &MessageCenterDialog::openKbDocumentRequested);
        connect(row, &MessageRowWidget::openTeamRequested, this,
                [this](const QString &id) { emit switchToTeamRequested(id); });
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, row);

        auto *divider = new QFrame(this);
        divider->setFrameShape(QFrame::HLine);
        theme::styleDynamic(divider, [divider]() {
            divider->setStyleSheet(
                QStringLiteral("background: %1; max-height: 1px; border: none;").arg(theme::cssRgba(theme::dividerColor())));
        });
        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, divider);
    }

    updateHeader();
}
