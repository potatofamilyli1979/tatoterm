#include "knowledgebase/kbdiscussionpanel.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/syncclient.h"
#include "style/theme.h"

namespace {
qint64 parseIsoMs(const QString &text)
{
    QDateTime dt = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(text, Qt::ISODate);
    return dt.isValid() ? dt.toMSecsSinceEpoch() : 0;
}

QString formatTime(qint64 epochMs)
{
    if (epochMs <= 0)
        return QString();
    return QDateTime::fromMSecsSinceEpoch(epochMs).toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}
} // namespace

KbDiscussionPanel::KbDiscussionPanel(SyncClient *syncClient, QWidget *parent)
    : QWidget(parent), m_syncClient(syncClient)
{
    setObjectName(QStringLiteral("KbDiscussionPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(this, [this]() {
        setStyleSheet(QStringLiteral("QWidget#KbDiscussionPanel { background: %1; border-top: 1px solid %2; }")
                          .arg(theme::cssRgba(theme::textAlpha(3)), theme::cssRgba(theme::dividerColor())));
    });

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace4(), theme::kSpace2(), theme::kSpace4(), theme::kSpace3());
    root->setSpacing(theme::kSpace2());

    auto *head = new QHBoxLayout();
    head->setSpacing(theme::kSpace2());
    m_titleLabel = new QLabel(tr("讨论"), this);
    m_titleLabel->setObjectName(QStringLiteral("EditorSectionTitle"));
    head->addWidget(m_titleLabel);
    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(false);
    m_statusLabel->setFont(theme::monoFont(9));
    theme::styleDynamic(m_statusLabel, [this]() {
        m_statusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    head->addWidget(m_statusLabel, 1);
    auto *refreshButton = new QPushButton(tr("刷新"), this);
    theme::styleButton(refreshButton, theme::ButtonVariant::Ghost);
    connect(refreshButton, &QPushButton::clicked, this, &KbDiscussionPanel::refresh);
    head->addWidget(refreshButton);
    root->addLayout(head);

    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    // 面板自己的浅色底（见上面 styleDynamic）要能透到评论列表里，不能让
    // QScrollArea 的 viewport 用 palette base 铺一层纯白/纯黑。
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    m_scroll->viewport()->setAutoFillBackground(false);
    m_rowsHost = new QWidget(m_scroll);
    m_rowsHost->setObjectName(QStringLiteral("KbDiscussionRows"));
    m_rowsHost->setAutoFillBackground(false);
    m_rowsLayout = new QVBoxLayout(m_rowsHost);
    m_rowsLayout->setContentsMargins(0, 0, 0, 0);
    m_rowsLayout->setSpacing(theme::kSpace2());
    m_scroll->setWidget(m_rowsHost);
    root->addWidget(m_scroll, 1);

    auto *replyRow = new QHBoxLayout();
    replyRow->setSpacing(theme::kSpace2());
    m_replyLabel = new QLabel(this);
    m_replyLabel->setVisible(false);
    replyRow->addWidget(m_replyLabel, 1);
    m_cancelReplyButton = new QPushButton(tr("取消"), this);
    theme::styleButton(m_cancelReplyButton, theme::ButtonVariant::Ghost);
    m_cancelReplyButton->setVisible(false);
    connect(m_cancelReplyButton, &QPushButton::clicked, this, &KbDiscussionPanel::cancelReply);
    replyRow->addWidget(m_cancelReplyButton);
    root->addLayout(replyRow);

    auto *sendShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Return")), this);
    sendShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sendShortcut, &QShortcut::activated, this, &KbDiscussionPanel::submit);

    auto *composerRow = new QHBoxLayout();
    composerRow->setSpacing(theme::kSpace2());
    m_composer = new QPlainTextEdit(this);
    m_composer->setPlaceholderText(tr("写下你的看法…（Ctrl+Enter 发送）"));
    m_composer->setFixedHeight(64);
    composerRow->addWidget(m_composer, 1);
    m_sendButton = new QPushButton(tr("发表"), this);
    theme::styleButton(m_sendButton, theme::ButtonVariant::Primary);
    connect(m_sendButton, &QPushButton::clicked, this, &KbDiscussionPanel::submit);
    composerRow->addWidget(m_sendButton, 0, Qt::AlignBottom);
    root->addLayout(composerRow);

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(10 * 1000);
    connect(m_pollTimer, &QTimer::timeout, this, &KbDiscussionPanel::refresh);

    setDocumentId(QString());
}

void KbDiscussionPanel::setDocumentId(const QString &serverDocId)
{
    if (m_documentId == serverDocId)
        return;
    m_documentId = serverDocId;
    m_loading = false;
    m_comments.clear();
    cancelReply();
    rebuildRows();
    updateHeader();
    if (m_documentId.isEmpty()) {
        setStatus(tr("这篇文档同步到服务器后才能讨论。"));
        m_composer->setEnabled(false);
        m_sendButton->setEnabled(false);
        return;
    }
    const bool loggedIn = m_syncClient != nullptr && m_syncClient->isLoggedIn();
    m_composer->setEnabled(loggedIn);
    m_sendButton->setEnabled(loggedIn);
    if (isVisible())
        refresh();
}

void KbDiscussionPanel::refresh()
{
    if (m_documentId.isEmpty()) {
        setStatus(tr("这篇文档同步到服务器后才能讨论。"));
        return;
    }
    if (m_syncClient == nullptr || !m_syncClient->isLoggedIn()) {
        setStatus(tr("登录账号后可以参与讨论。"));
        return;
    }
    if (m_loading)
        return;
    m_loading = true;
    setStatus(tr("正在加载…"));

    const QString docId = m_documentId;
    QPointer<KbDiscussionPanel> self(this);
    m_syncClient->apiGet(
        QStringLiteral("/api/kb/documents/%1/comments/").arg(docId),
        [self, docId](bool ok, const QJsonObject &payload, const QString &error) {
            if (self == nullptr)
                return;
            if (self->m_documentId != docId)
                return; // 已经切到别的文档，这份响应作废
            self->m_loading = false;
            if (!ok) {
                self->setStatus(error, true);
                return;
            }
            self->parseComments(payload);
            self->rebuildRows();
            self->updateHeader();
            self->setStatus(QString());
        });
}

void KbDiscussionPanel::parseComments(const QJsonObject &payload)
{
    m_comments.clear();
    const QJsonArray comments = payload.value(QStringLiteral("comments")).toArray();
    m_comments.reserve(comments.size());
    for (const QJsonValue &value : comments) {
        const QJsonObject o = value.toObject();
        const QJsonObject author = o.value(QStringLiteral("author")).toObject();
        Comment comment;
        comment.id = o.value(QStringLiteral("id")).toString();
        comment.parentId = o.value(QStringLiteral("parent")).toString();
        comment.body = o.value(QStringLiteral("body")).toString();
        comment.authorName = author.value(QStringLiteral("name")).toString();
        comment.authorId = static_cast<qint64>(author.value(QStringLiteral("id")).toDouble());
        comment.createdAt = parseIsoMs(o.value(QStringLiteral("created_at")).toString());
        m_comments.append(comment);
    }
}

void KbDiscussionPanel::updateHeader()
{
    m_titleLabel->setText(m_comments.isEmpty() ? tr("讨论") : tr("讨论 · %1").arg(m_comments.size()));
}

void KbDiscussionPanel::rebuildRows()
{
    while (QLayoutItem *item = m_rowsLayout->takeAt(0)) {
        if (QWidget *w = item->widget())
            w->deleteLater();
        delete item;
    }

    if (m_documentId.isEmpty() || m_comments.isEmpty()) {
        m_rowsLayout->addStretch(1);
        return;
    }

    QSet<QString> ids;
    for (const Comment &comment : m_comments)
        ids.insert(comment.id);

    // 每条顶层评论后面紧跟它的回复——先按 parent 分组再画，不能"所有顶层
    // 评论画完再画所有回复"：那样多条讨论串交叉在一起，回复看起来像挂到了
    // 别人的评论下面。
    for (const Comment &comment : m_comments) {
        if (!comment.parentId.isEmpty() && ids.contains(comment.parentId))
            continue;
        addCommentRow(comment, false);
        for (const Comment &reply : m_comments) {
            if (reply.parentId == comment.id)
                addCommentRow(reply, true);
        }
    }
    // 父评论被软删/不存在时把回复当顶层显示，不能让它从讨论区里消失。
    for (const Comment &comment : m_comments) {
        if (!comment.parentId.isEmpty() && !ids.contains(comment.parentId))
            addCommentRow(comment, false);
    }
    m_rowsLayout->addStretch(1);
}

void KbDiscussionPanel::addCommentRow(const Comment &comment, bool isReply)
{
    auto *row = new QWidget(m_rowsHost);
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(isReply ? theme::kSpace6() : 0, 0, 0, 0);
    layout->setSpacing(2);

    auto *head = new QHBoxLayout();
    head->setSpacing(theme::kSpace2());
    auto *author = new QLabel(comment.authorName.isEmpty() ? tr("未知用户") : comment.authorName, row);
    author->setObjectName(QStringLiteral("EditorCommentAuthor"));
    head->addWidget(author);
    auto *time = new QLabel(formatTime(comment.createdAt), row);
    time->setFont(theme::monoFont(8));
    theme::styleDynamic(time, [time]() {
        time->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(50))));
    });
    head->addWidget(time);
    head->addStretch(1);

    auto *replyButton = new QToolButton(row);
    replyButton->setText(tr("回复"));
    replyButton->setCursor(Qt::PointingHandCursor);
    connect(replyButton, &QToolButton::clicked, this, [this, comment]() {
        m_replyToId = comment.id;
        m_replyLabel->setText(tr("正在回复 %1").arg(comment.authorName.isEmpty() ? tr("这条评论") : comment.authorName));
        m_replyLabel->setVisible(true);
        m_cancelReplyButton->setVisible(true);
        m_composer->setFocus();
    });
    head->addWidget(replyButton);

    if (comment.authorId > 0
        && (m_syncClient == nullptr || comment.authorId != m_syncClient->currentUserId())) {
        auto *pmButton = new QToolButton(row);
        pmButton->setText(tr("私信"));
        pmButton->setCursor(Qt::PointingHandCursor);
        connect(pmButton, &QToolButton::clicked, this, [this, comment]() {
            emit privateMessageRequested(comment.authorId, comment.authorName);
        });
        head->addWidget(pmButton);
    }
    layout->addLayout(head);

    auto *body = new QLabel(comment.body, row);
    body->setWordWrap(true);
    body->setTextFormat(Qt::PlainText);
    body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(body);

    m_rowsLayout->addWidget(row);
}

void KbDiscussionPanel::submit()
{
    if (m_documentId.isEmpty() || m_syncClient == nullptr || !m_syncClient->isLoggedIn())
        return;
    const QString body = m_composer->toPlainText().trimmed();
    if (body.isEmpty())
        return;

    QJsonObject payload;
    payload.insert(QStringLiteral("body"), body);
    if (!m_replyToId.isEmpty())
        payload.insert(QStringLiteral("parent"), m_replyToId);

    m_sendButton->setEnabled(false);
    setStatus(tr("正在发表…"));
    QPointer<KbDiscussionPanel> self(this);
    m_syncClient->apiPost(
        QStringLiteral("/api/kb/documents/%1/comments/").arg(m_documentId), payload,
        [self](bool ok, const QJsonObject &, const QString &error) {
            if (self == nullptr)
                return;
            self->m_sendButton->setEnabled(true);
            if (!ok) {
                self->setStatus(error, true);
                return;
            }
            self->m_composer->clear();
            self->cancelReply();
            self->refresh();
        });
}

void KbDiscussionPanel::cancelReply()
{
    m_replyToId.clear();
    m_replyLabel->clear();
    m_replyLabel->setVisible(false);
    m_cancelReplyButton->setVisible(false);
}

void KbDiscussionPanel::setStatus(const QString &text, bool isError)
{
    m_statusLabel->setText(text);
    m_statusLabel->setStyleSheet(
        text.isEmpty()
            ? QString()
            : QStringLiteral("color: %1;")
                  .arg(isError ? theme::accent700().name() : theme::cssRgba(theme::textAlpha(60))));
}

void KbDiscussionPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_pollTimer->start();
    refresh();
}

void KbDiscussionPanel::hideEvent(QHideEvent *event)
{
    m_pollTimer->stop();
    QWidget::hideEvent(event);
}
