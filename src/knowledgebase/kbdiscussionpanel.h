#pragma once

#include <QVector>
#include <QWidget>

class SyncClient;
class QJsonObject;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;

// 文档讨论区——嵌在知识库编辑器/共享文档查看器下方，跟正文同屏（上下分栏）。
//
// 数据不落本地：每次打开/每 10 秒从服务端拉一次。评论是"看当下"的数据，
// 缓存到本地再合并要处理别人删评论、编辑评论这些分支，收益远小于成本。
//
// 自己的文档要先同步到服务端才有讨论——本地文档的 id 在第一次 push 成功前
// 服务端并不认识它（见 kbdocument.h 的 serverId 注释）。setDocumentId() 传空
// 就会显示"同步后才能讨论"，而不是发一个必然 404 的请求。
class KbDiscussionPanel : public QWidget
{
    Q_OBJECT

public:
    explicit KbDiscussionPanel(SyncClient *syncClient, QWidget *parent = nullptr);

    // serverDocId 是服务端 KbDocument 的 UUID（自己的文档 = serverId，
    // 共享文档 = 清单里的 id）。传空表示当前文档还不能讨论。
    void setDocumentId(const QString &serverDocId);
    // 显示出来/切到这篇文档时立即拉一次，不用等 10 秒定时器。
    void refresh();

signals:
    // 点某条评论上的「私信」——id 是服务端 user id。由 KbView 一路转给
    // ConnectionManagerView 打开私信窗口。
    void privateMessageRequested(qint64 userId, const QString &name);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct Comment
    {
        QString id;
        QString parentId;
        QString body;
        QString authorName;
        qint64 authorId = 0;
        qint64 createdAt = 0;
    };

    void parseComments(const QJsonObject &payload);
    void rebuildRows();
    void addCommentRow(const Comment &comment, bool isReply);
    void updateHeader();
    void submit();
    void cancelReply();
    void setStatus(const QString &text, bool isError = false);

    SyncClient *m_syncClient = nullptr;
    QString m_documentId;

    QLabel *m_titleLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_rowsHost = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    QLabel *m_replyLabel = nullptr;
    QPushButton *m_cancelReplyButton = nullptr;
    QPlainTextEdit *m_composer = nullptr;
    QPushButton *m_sendButton = nullptr;
    QTimer *m_pollTimer = nullptr;

    QVector<Comment> m_comments;
    QString m_replyToId;
    bool m_loading = false;
};
