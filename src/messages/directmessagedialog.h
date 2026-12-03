#pragma once

#include <QVector>

#include "app/framelessdialog.h"

class SyncClient;
class TeamStore;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;
class QTimer;
class QShowEvent;
class QHideEvent;

// 私信窗口——右侧图标栏「私信」入口。左边会话列表、右边对话。
//
// 数据全部来自 /api/messages/（server/directmessages/），不落本地：私信是
// 服务端唯一真源，客户端缓存反而要处理"对方撤回/已读"这类状态。会话列表
// 按对端用户聚合，没有 Conversation 表（见服务端 api.py 的说明）。
//
// 本窗口同时是"从讨论区某条评论私信作者"的落点：openWithUser() 会在还没有
// 会话时先建一个临时条目，发第一条消息之后它自然出现在服务端会话列表里。
class DirectMessageDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit DirectMessageDialog(SyncClient *syncClient, TeamStore *teamStore, QWidget *parent = nullptr);

    // peerName 只用于在会话列表里先显示一个临时条目，服务端返回后会用真名覆盖。
    void openWithUser(qint64 userId, const QString &peerName);

signals:
    // 发信/标已读之后未读角标要变——由 ConnectionManagerView 接住刷新图标。
    void threadsChanged();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct Message
    {
        qint64 senderId = 0;
        QString senderName;
        QString body;
        qint64 createdAt = 0;
    };

    void reloadThreads();
    void selectPeer(qint64 userId, const QString &peerName);
    void fetchConversation();
    void renderMessages();
    void sendCurrent();
    void markCurrentRead();
    void startNewConversation();
    void setStatus(const QString &text, bool isError = false);

    SyncClient *m_syncClient = nullptr;
    TeamStore *m_teamStore = nullptr;

    QListWidget *m_threadList = nullptr;
    QLabel *m_peerLabel = nullptr;
    QTextBrowser *m_messagesView = nullptr;
    QPlainTextEdit *m_composer = nullptr;
    QPushButton *m_sendButton = nullptr;
    QPushButton *m_newButton = nullptr;
    QLabel *m_status = nullptr;
    QTimer *m_pollTimer = nullptr;

    qint64 m_peerId = 0;
    QString m_peerName;
    QVector<Message> m_messages;
    bool m_loadingMessages = false;
};
