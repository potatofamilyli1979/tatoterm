#include "messages/directmessagedialog.h"

#include <QAction>
#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include "core/syncclient.h"
#include "style/theme.h"
#include "team/teamstore.h"

namespace {
constexpr int kPeerIdRole = Qt::UserRole + 1;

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
    return QDateTime::fromMSecsSinceEpoch(epochMs).toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
}
} // namespace

DirectMessageDialog::DirectMessageDialog(SyncClient *syncClient, TeamStore *teamStore, QWidget *parent)
    : FramelessDialog(parent), m_syncClient(syncClient), m_teamStore(teamStore)
{
    setWindowTitle(tr("私信"));
    resize(820, 560);
    setMinimumSize(640, 420);

    auto *root = new QHBoxLayout();
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ── 左：会话列表 ──
    auto *listSide = new QWidget(this);
    listSide->setFixedWidth(240);
    auto *listLayout = new QVBoxLayout(listSide);
    listLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    listLayout->setSpacing(theme::kSpace2());

    m_newButton = new QPushButton(tr("新建私信"), listSide);
    theme::styleButton(m_newButton, theme::ButtonVariant::Secondary);
    connect(m_newButton, &QPushButton::clicked, this, &DirectMessageDialog::startNewConversation);
    listLayout->addWidget(m_newButton);

    m_threadList = new QListWidget(listSide);
    m_threadList->setFrameShape(QFrame::NoFrame);
    listLayout->addWidget(m_threadList, 1);
    connect(m_threadList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current, QListWidgetItem *) {
        if (current == nullptr)
            return;
        const qint64 id = current->data(kPeerIdRole).toLongLong();
        if (id > 0 && id != m_peerId)
            selectPeer(id, current->toolTip().section('\n', 0, 0));
    });
    root->addWidget(listSide);

    // ── 右：对话 ──
    auto *chatSide = new QWidget(this);
    auto *chatLayout = new QVBoxLayout(chatSide);
    chatLayout->setContentsMargins(theme::kSpace4(), theme::kSpace3(), theme::kSpace4(), theme::kSpace3());
    chatLayout->setSpacing(theme::kSpace2());

    m_peerLabel = new QLabel(tr("选择一段会话"), chatSide);
    m_peerLabel->setObjectName(QStringLiteral("EditorSectionTitle"));
    chatLayout->addWidget(m_peerLabel);

    m_messagesView = new QTextBrowser(chatSide);
    m_messagesView->setFrameShape(QFrame::NoFrame);
    m_messagesView->setOpenExternalLinks(false);
    chatLayout->addWidget(m_messagesView, 1);

    m_status = new QLabel(chatSide);
    m_status->setWordWrap(true);
    m_status->setFont(theme::monoFont(9));
    chatLayout->addWidget(m_status);

    auto *composerRow = new QHBoxLayout();
    composerRow->setSpacing(theme::kSpace2());
    m_composer = new QPlainTextEdit(chatSide);
    m_composer->setPlaceholderText(tr("输入私信…（Ctrl+Enter 发送）"));
    m_composer->setFixedHeight(70);
    composerRow->addWidget(m_composer, 1);
    m_sendButton = new QPushButton(tr("发送"), chatSide);
    theme::styleButton(m_sendButton, theme::ButtonVariant::Primary);
    connect(m_sendButton, &QPushButton::clicked, this, &DirectMessageDialog::sendCurrent);
    composerRow->addWidget(m_sendButton, 0, Qt::AlignBottom);
    chatLayout->addLayout(composerRow);

    auto *sendShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Return")), this);
    sendShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sendShortcut, &QShortcut::activated, this, &DirectMessageDialog::sendCurrent);

    root->addWidget(chatSide, 1);
    bodyLayout()->addLayout(root);

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(10 * 1000);
    connect(m_pollTimer, &QTimer::timeout, this, [this]() {
        reloadThreads();
        if (m_peerId > 0)
            fetchConversation();
    });

    const bool loggedIn = m_syncClient != nullptr && m_syncClient->isLoggedIn();
    m_composer->setEnabled(loggedIn && m_peerId > 0);
    m_sendButton->setEnabled(loggedIn && m_peerId > 0);
    m_newButton->setEnabled(loggedIn);
    if (!loggedIn)
        setStatus(tr("请先登录账号。"), true);
}

void DirectMessageDialog::openWithUser(qint64 userId, const QString &peerName)
{
    if (userId <= 0)
        return;
    m_peerName = peerName;
    selectPeer(userId, peerName);
    show();
    raise();
    activateWindow();
}

void DirectMessageDialog::showEvent(QShowEvent *event)
{
    FramelessDialog::showEvent(event);
    m_pollTimer->start();
    const bool loggedIn = m_syncClient != nullptr && m_syncClient->isLoggedIn();
    m_composer->setEnabled(loggedIn && m_peerId > 0);
    m_sendButton->setEnabled(loggedIn && m_peerId > 0);
    m_newButton->setEnabled(loggedIn);
    if (!loggedIn) {
        setStatus(tr("请先登录账号。"), true);
        return;
    }
    reloadThreads();
    if (m_peerId > 0)
        fetchConversation();
}

void DirectMessageDialog::hideEvent(QHideEvent *event)
{
    m_pollTimer->stop();
    FramelessDialog::hideEvent(event);
}

void DirectMessageDialog::reloadThreads()
{
    if (m_syncClient == nullptr || !m_syncClient->isLoggedIn())
        return;
    QPointer<DirectMessageDialog> self(this);
    m_syncClient->apiGet(QStringLiteral("/api/messages/threads/"),
                         [self](bool ok, const QJsonObject &payload, const QString &error) {
                             if (self == nullptr)
                                 return;
                             if (!ok) {
                                 self->setStatus(error, true);
                                 return;
                             }
                             const QJsonArray threads = payload.value(QStringLiteral("threads")).toArray();

                             self->m_threadList->blockSignals(true);
                             self->m_threadList->clear();
                             bool currentPresent = false;
                             for (const QJsonValue &value : threads) {
                                 const QJsonObject thread = value.toObject();
                                 const QJsonObject peer = thread.value(QStringLiteral("peer")).toObject();
                                 const qint64 peerId =
                                     static_cast<qint64>(peer.value(QStringLiteral("id")).toDouble());
                                 if (peerId <= 0)
                                     continue;
                                 const QString name = peer.value(QStringLiteral("name")).toString();
                                 const QString email = peer.value(QStringLiteral("email")).toString();
                                 const int unread = thread.value(QStringLiteral("unread")).toInt();
                                 const QString lastBody = thread.value(QStringLiteral("last"))
                                                              .toObject()
                                                              .value(QStringLiteral("body"))
                                                              .toString();
                                 QString preview = lastBody.simplified();
                                 if (preview.size() > 28)
                                     preview = preview.left(28) + QStringLiteral("…");
                                 auto *item = new QListWidgetItem(
                                     unread > 0 ? tr("%1 (%2)\n%3").arg(name).arg(unread).arg(preview)
                                                : QStringLiteral("%1\n%2").arg(name, preview),
                                     self->m_threadList);
                                 item->setData(kPeerIdRole, peerId);
                                 item->setToolTip(QStringLiteral("%1\n%2").arg(name, email));
                                 if (peerId == self->m_peerId) {
                                     currentPresent = true;
                                     self->m_threadList->setCurrentItem(item);
                                 }
                             }
                             if (!currentPresent && self->m_peerId > 0) {
                                 auto *item = new QListWidgetItem(self->m_peerName, self->m_threadList);
                                 item->setData(kPeerIdRole, self->m_peerId);
                                 item->setToolTip(self->m_peerName);
                                 self->m_threadList->setCurrentItem(item);
                             }
                             self->m_threadList->blockSignals(false);
                             if (threads.isEmpty())
                                 self->setStatus(tr("还没有私信。"));
                         });
}

void DirectMessageDialog::selectPeer(qint64 userId, const QString &peerName)
{
    if (userId <= 0)
        return;
    m_peerId = userId;
    m_peerName = peerName;
    m_peerLabel->setText(peerName.isEmpty() ? tr("私信") : tr("与 %1 的私信").arg(peerName));

    // 列表里还没有这个人的会话时，先插一条临时条目，让"从评论私信作者"看起来
    // 像正常打开了一段会话；服务端返回后 reloadThreads() 会换成真名。
    bool found = false;
    for (int i = 0; i < m_threadList->count(); ++i) {
        if (m_threadList->item(i)->data(kPeerIdRole).toLongLong() == userId) {
            found = true;
            m_threadList->blockSignals(true);
            m_threadList->setCurrentRow(i);
            m_threadList->blockSignals(false);
            break;
        }
    }
    if (!found) {
        m_threadList->blockSignals(true);
        auto *item = new QListWidgetItem(peerName.isEmpty() ? tr("新会话") : peerName, m_threadList);
        item->setData(kPeerIdRole, userId);
        item->setToolTip(peerName);
        m_threadList->setCurrentItem(item);
        m_threadList->blockSignals(false);
    }

    const bool loggedIn = m_syncClient != nullptr && m_syncClient->isLoggedIn();
    m_composer->setEnabled(loggedIn);
    m_sendButton->setEnabled(loggedIn);
    m_messages.clear();
    renderMessages();
    // 上一个对端的请求可能还在路上；切人时把闸门打开，让新请求能发出去，
    // 旧响应靠 fetchConversation() 里的 peer 校验丢弃。
    m_loadingMessages = false;
    if (loggedIn)
        fetchConversation();
}

void DirectMessageDialog::fetchConversation()
{
    if (m_peerId <= 0 || m_syncClient == nullptr || !m_syncClient->isLoggedIn())
        return;
    if (m_loadingMessages)
        return;
    m_loadingMessages = true;
    setStatus(tr("正在加载…"));
    const qint64 peerId = m_peerId;
    QPointer<DirectMessageDialog> self(this);
    m_syncClient->apiGet(
        QStringLiteral("/api/messages/with/%1/").arg(peerId),
        [self, peerId](bool ok, const QJsonObject &payload, const QString &error) {
            if (self == nullptr)
                return;
            if (self->m_peerId != peerId)
                return; // 用户已经切到别的会话，这份响应作废
            self->m_loadingMessages = false;
            if (!ok) {
                self->setStatus(error, true);
                return;
            }
            const QJsonObject peer = payload.value(QStringLiteral("peer")).toObject();
            const QString name = peer.value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) {
                self->m_peerName = name;
                self->m_peerLabel->setText(tr("与 %1 的私信").arg(name));
            }
            self->m_messages.clear();
            for (const QJsonValue &value : payload.value(QStringLiteral("messages")).toArray()) {
                const QJsonObject message = value.toObject();
                Message msg;
                const QJsonObject sender = message.value(QStringLiteral("sender")).toObject();
                msg.senderId = static_cast<qint64>(sender.value(QStringLiteral("id")).toDouble());
                msg.senderName = sender.value(QStringLiteral("name")).toString();
                msg.body = message.value(QStringLiteral("body")).toString();
                msg.createdAt = parseIsoMs(message.value(QStringLiteral("created_at")).toString());
                self->m_messages.append(msg);
            }
            self->renderMessages();
            self->setStatus(QString());
            self->markCurrentRead();
        });
}

void DirectMessageDialog::renderMessages()
{
    if (m_messages.isEmpty()) {
        m_messagesView->clear();
        return;
    }
    const qint64 me = m_syncClient != nullptr ? m_syncClient->currentUserId() : 0;
    QColor ownBg = theme::accent();
    ownBg.setAlpha(38);
    const QString ownColor = theme::cssRgba(ownBg);
    const QString peerColor = theme::cssRgba(theme::textAlpha(6));
    const QString muted = theme::cssRgba(theme::textAlpha(55));

    QString html;
    for (const Message &message : m_messages) {
        const bool mine = message.senderId == me;
        html += QStringLiteral("<div style=\"margin:8px 0;\">"
                               "<div style=\"font-size:11px;color:%1;\">%2 · %3</div>"
                               "<span style=\"background-color:%4;padding:4px 6px;\">%5</span>"
                               "</div>")
                    .arg(muted,
                         (mine ? tr("我") : message.senderName).toHtmlEscaped(),
                         formatTime(message.createdAt),
                         mine ? ownColor : peerColor,
                         message.body.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
    }
    m_messagesView->setHtml(html);
    m_messagesView->verticalScrollBar()->setValue(m_messagesView->verticalScrollBar()->maximum());
}

void DirectMessageDialog::sendCurrent()
{
    if (m_peerId <= 0 || m_syncClient == nullptr || !m_syncClient->isLoggedIn())
        return;
    const QString body = m_composer->toPlainText().trimmed();
    if (body.isEmpty())
        return;
    m_sendButton->setEnabled(false);
    setStatus(tr("正在发送…"));
    QPointer<DirectMessageDialog> self(this);
    m_syncClient->apiPost(QStringLiteral("/api/messages/with/%1/").arg(m_peerId),
                          QJsonObject{{QStringLiteral("body"), body}},
                          [self](bool ok, const QJsonObject &, const QString &error) {
                              if (self == nullptr)
                                  return;
                              self->m_sendButton->setEnabled(true);
                              if (!ok) {
                                  self->setStatus(error, true);
                                  return;
                              }
                              self->m_composer->clear();
                              self->setStatus(QString());
                              self->fetchConversation();
                              self->reloadThreads();
                              emit self->threadsChanged();
                          });
}

void DirectMessageDialog::markCurrentRead()
{
    if (m_peerId <= 0 || m_syncClient == nullptr || !m_syncClient->isLoggedIn())
        return;
    const qint64 peerId = m_peerId;
    QPointer<DirectMessageDialog> self(this);
    m_syncClient->apiPost(QStringLiteral("/api/messages/with/%1/read/").arg(peerId), QJsonObject(),
                          [self, peerId](bool ok, const QJsonObject &, const QString &) {
                              if (self == nullptr || !ok || self->m_peerId != peerId)
                                  return;
                              self->reloadThreads();
                              emit self->threadsChanged();
                          });
}

void DirectMessageDialog::startNewConversation()
{
    if (m_syncClient == nullptr || !m_syncClient->isLoggedIn()) {
        setStatus(tr("请先登录账号。"), true);
        return;
    }
    if (m_teamStore == nullptr)
        return;

    QMenu menu(this);
    QSet<qint64> seen;
    const QString myEmail = TeamStore::currentUserEmail();
    for (const Team &team : m_teamStore->myTeams()) {
        for (const TeamMember &member : team.members) {
            if (member.userId <= 0 || seen.contains(member.userId))
                continue;
            if (!myEmail.isEmpty() && member.email == myEmail)
                continue;
            seen.insert(member.userId);
            const QString label = tr("%1 · %2").arg(member.name.isEmpty() ? member.email : member.name, team.name);
            QAction *action = menu.addAction(label);
            const qint64 userId = member.userId;
            const QString name = member.name.isEmpty() ? member.email : member.name;
            connect(action, &QAction::triggered, this, [this, userId, name]() { openWithUser(userId, name); });
        }
    }
    if (seen.isEmpty()) {
        setStatus(tr("没有可发起私信的联系人（团队成员需要先有服务端账号）。"), true);
        return;
    }
    menu.exec(m_newButton->mapToGlobal(QPoint(0, m_newButton->height())));
}

void DirectMessageDialog::setStatus(const QString &text, bool isError)
{
    m_status->setText(text);
    m_status->setStyleSheet(
        text.isEmpty()
            ? QString()
            : QStringLiteral("color: %1;")
                  .arg(isError ? theme::accent700().name() : theme::cssRgba(theme::textAlpha(55))));
}
