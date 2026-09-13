#include "messages/messagerowwidget.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>

#include "messages/messagestore.h"
#include "style/theme.h"

namespace
{
QString formatTimestamp(qint64 ms)
{
    const QDateTime dt = QDateTime::fromMSecsSinceEpoch(ms);
    const QDate today = QDate::currentDate();
    if (dt.date() == today)
        return dt.toString(QStringLiteral("HH:mm"));
    if (dt.date() == today.addDays(-1))
        return QCoreApplication::translate("MessageRowWidget", "昨天 ") + dt.toString(QStringLiteral("HH:mm"));
    return dt.toString(QCoreApplication::translate("MessageRowWidget", "M月d日"));
}

QLabel *makeTag(const QString &text, const QString &variant, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("tag", variant);
    return label;
}

QLabel *makeMuted(const QString &text, QWidget *parent, bool mono = false)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("muted", true);
    if (mono)
        label->setProperty("mono", true);
    return label;
}

// 行内嵌的 accent 色可点击文字("在知识库中打开"/"查看并升级")——跟
// team/teamlistpanel.cpp 的 TeamRowWidget 同一个套路，用 std::function
// 回调代替信号，不需要给匿名命名空间局部类加 Q_OBJECT/走 moc。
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

QString categoryLabel(MessageCategory category)
{
    switch (category) {
    case MessageCategory::Invite:
        return QCoreApplication::translate("MessageRowWidget", "邀请");
    case MessageCategory::Apply:
        return QCoreApplication::translate("MessageRowWidget", "申请");
    case MessageCategory::Share:
        return QCoreApplication::translate("MessageRowWidget", "共享");
    case MessageCategory::Assist:
        return QCoreApplication::translate("MessageRowWidget", "协助");
    case MessageCategory::System:
        return QCoreApplication::translate("MessageRowWidget", "系统");
    }
    return QString();
}
} // namespace

MessageRowWidget::MessageRowWidget(const Message &message, MessageStore *store, QWidget *parent)
    : QWidget(parent), m_message(message), m_store(store)
{
    rebuild();
}

void MessageRowWidget::paintEvent(QPaintEvent *event)
{
    // 未读底色手绘在这里，不用 setStyleSheet()——跟 team/teamlistpanel.cpp
    // 的 TeamRowWidget 同一个坑：setStyleSheet() 设的 background 会顺着控件树
    // 渗透进 topRow 这些没有自己 objectName 的子 widget，各自也画一份背景，
    // 看起来像好几层叠加的框。手绘只画在这个 widget 自己身上，子控件保持
    // 透明。
    if (!m_message.read) {
        QPainter painter(this);
        QColor tint = theme::accent();
        tint.setAlpha(20); // ~8%，仿设计稿未读卡片的浅 accent 底
        painter.fillRect(rect(), tint);
    }
    QWidget::paintEvent(event);
}

void MessageRowWidget::mousePressEvent(QMouseEvent *event)
{
    // 点在按钮/输入框上的事件不会冒泡到这里(它们自己会先消费掉)；点在行
    // 空白处/纯文本标签上才会落到这个 widget 本身——跟设计稿"点单条...才
    // 清"未读的规则一致，打开消息中心整体不自动清未读。
    if (event->button() == Qt::LeftButton && !m_message.read && m_store)
        m_store->markRead(m_message.id);
    QWidget::mousePressEvent(event);
}

void MessageRowWidget::rebuild()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    root->setSpacing(theme::kSpace2());

    auto *topRow = new QWidget(this);
    auto *topLayout = new QHBoxLayout(topRow);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(theme::kSpace2());

    auto *dot = new QLabel(topRow);
    dot->setFixedSize(5, 5);
    if (!m_message.read) {
        theme::styleDynamic(dot, [dot]() { dot->setStyleSheet(QStringLiteral("background: %1;").arg(theme::accent().name())); });
    }
    topLayout->addWidget(dot, 0, Qt::AlignVCenter);

    topLayout->addWidget(makeTag(categoryLabel(m_message.category), m_message.read ? QStringLiteral("neutral") : QStringLiteral("accent"), topRow));

    auto *titleLabel = new QLabel(m_message.title, topRow);
    QFont titleFont = titleLabel->font();
    titleFont.setBold(!m_message.read);
    titleLabel->setFont(titleFont);
    topLayout->addWidget(titleLabel);
    topLayout->addStretch(1);
    topLayout->addWidget(makeMuted(formatTimestamp(m_message.timestamp), topRow, true));

    auto *deleteButton = new QToolButton(topRow);
    deleteButton->setText(QStringLiteral("✕"));
    deleteButton->setCursor(Qt::PointingHandCursor);
    const QString messageId = m_message.id;
    connect(deleteButton, &QToolButton::clicked, this, [this, messageId]() {
        if (m_store)
            m_store->remove(messageId);
    });
    topLayout->addWidget(deleteButton);
    root->addWidget(topRow);

    const bool actionable = m_message.category == MessageCategory::Invite || m_message.category == MessageCategory::Apply;

    if (actionable && m_message.resolved) {
        root->addWidget(makeMuted(m_message.resolutionText, this));
    } else if (actionable && !m_message.resolved) {
        if (!m_message.body.isEmpty()) {
            auto *bodyLabel = new QLabel(m_message.body, this);
            bodyLabel->setWordWrap(true);
            root->addWidget(bodyLabel);
        }

        auto *actionRow = new QWidget(this);
        auto *actionLayout = new QHBoxLayout(actionRow);
        actionLayout->setContentsMargins(0, 0, 0, 0);
        actionLayout->setSpacing(theme::kSpace2());

        QLineEdit *reasonEdit = nullptr;
        if (m_message.category == MessageCategory::Apply) {
            reasonEdit = new QLineEdit(actionRow);
            reasonEdit->setPlaceholderText(tr("拒绝理由（可选）"));
            actionLayout->addWidget(reasonEdit, 1);
        } else {
            actionLayout->addStretch(1);
        }

        auto *rejectButton = new QPushButton(tr("拒绝"), actionRow);
        theme::styleButton(rejectButton, theme::ButtonVariant::Secondary);
        auto *acceptButton = new QPushButton(
            m_message.category == MessageCategory::Apply ? tr("同意") : tr("接受"), actionRow);
        theme::styleButton(acceptButton, theme::ButtonVariant::Primary);

        if (m_message.category == MessageCategory::Invite) {
            connect(rejectButton, &QPushButton::clicked, this, [this, messageId]() {
                if (m_store)
                    m_store->declineInvite(messageId);
            });
            connect(acceptButton, &QPushButton::clicked, this, [this, messageId]() {
                if (m_store)
                    m_store->acceptInvite(messageId);
            });
        } else {
            connect(rejectButton, &QPushButton::clicked, this, [this, messageId, reasonEdit]() {
                if (m_store)
                    m_store->rejectApply(messageId, reasonEdit ? reasonEdit->text().trimmed() : QString());
            });
            connect(acceptButton, &QPushButton::clicked, this, [this, messageId]() {
                if (m_store)
                    m_store->approveApply(messageId);
            });
        }

        actionLayout->addWidget(rejectButton);
        actionLayout->addWidget(acceptButton);
        root->addWidget(actionRow);
    } else if (m_message.category == MessageCategory::Assist) {
        // 协助消息：服务端在发起邀请时建的那条，推给协助方的消息中心。
        //
        // 消息里**没有会话 id**（服务端建 Message 时只写了标题/正文），所以这里
        // 不能直接调 accept——点那个入口是去拉"现在待我处理的邀请"再弹接受框
        // （见 SessionWindow::openPendingAssistInvites()）。这样也对：一条旧消息
        // 点进去时邀请可能早过期了，以服务端当下那份为准才不会拿一条僵尸邀请
        // 去 accept。
        if (!m_message.body.isEmpty()) {
            auto *bodyLabel = new QLabel(m_message.body, this);
            bodyLabel->setWordWrap(true);
            root->addWidget(bodyLabel);
        }
        auto *bodyRow = new QWidget(this);
        auto *bodyLayout = new QHBoxLayout(bodyRow);
        bodyLayout->setContentsMargins(0, 0, 0, 0);
        bodyLayout->setSpacing(4);
        auto *openLink = new ClickableLabel(tr("接受并加入"), bodyRow);
        openLink->onClick = [this]() { emit openAssistRequested(); };
        bodyLayout->addWidget(openLink);
        bodyLayout->addStretch(1);
        root->addWidget(bodyRow);
    } else if (m_message.category == MessageCategory::Share) {
        auto *bodyRow = new QWidget(this);
        auto *bodyLayout = new QHBoxLayout(bodyRow);
        bodyLayout->setContentsMargins(0, 0, 0, 0);
        bodyLayout->setSpacing(4);
        bodyLayout->addWidget(makeMuted(m_message.body + QStringLiteral(" · "), bodyRow));
        auto *openLink = new ClickableLabel(tr("在知识库中打开"), bodyRow);
        openLink->onClick = [this]() { emit openKbDocumentRequested(); };
        bodyLayout->addWidget(openLink);
        bodyLayout->addStretch(1);
        root->addWidget(bodyRow);
    } else if (m_message.category == MessageCategory::System) {
        auto *bodyRow = new QWidget(this);
        auto *bodyLayout = new QHBoxLayout(bodyRow);
        bodyLayout->setContentsMargins(0, 0, 0, 0);
        bodyLayout->setSpacing(4);
        const bool isUpgradeNotice = m_message.title.contains(tr("版本"));
        bodyLayout->addWidget(makeMuted(m_message.body + (isUpgradeNotice ? QStringLiteral(" · ") : QString()), bodyRow));
        if (isUpgradeNotice) {
            auto *upgradeLink = new ClickableLabel(tr("查看并升级"), bodyRow);
            upgradeLink->onClick = [this]() { emit openUpgradeRequested(); };
            bodyLayout->addWidget(upgradeLink);
        }
        bodyLayout->addStretch(1);
        root->addWidget(bodyRow);
    }
}
