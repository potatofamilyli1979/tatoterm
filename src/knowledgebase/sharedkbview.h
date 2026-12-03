#pragma once

#include <QJsonArray>
#include <QWidget>

class SyncClient;
class KbDiscussionPanel;
class QSplitter;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;
class QTimer;

// 共享知识库——别人共享给我的文档（团队共享 + 公开共享）。
//
// **数据不来自本地 KbDocumentStore，也不落本地**：共享文档是联网按需从服务端
// 拉的（见 docs/SERVER_ARCHITECTURE.md 的共享一节和 server/knowledgebase/
// shared.py）。这也是为什么它是一个独立的视图，而不是给 KbDocListPanel 加一个
// 筛选项——那一列是 KbDocumentStore 的模型视图，塞一批"不在 store 里的条目"
// 进去要么污染模型、要么处处特判。
//
// 不落本地顺带解决了"退出团队后团队文档要消失"：可见性由服务端每次现算，退出
// 之后下一次请求就查不到了，本地没有副本要清理。
//
// 只读。想改就点「保存到个人知识库」复制一份到自己名下——那一份是普通的本地
// 文档，走正常同步，原作者后续怎么改都跟它无关。
class SharedKbView : public QWidget
{
    Q_OBJECT

public:
    // scope 传 "team"/"public"，空字符串表示两者都要。构造之后要调一次
    // reload() 才会真正发请求——构造函数里不发，避免"面板还没显示就先打一次
    // 网络请求"。
    explicit SharedKbView(SyncClient *syncClient, QWidget *parent = nullptr);

    void setScope(const QString &scope);
    void reload();

signals:
    // 复制成功了，调用方(KbView)据此触发一次同步，副本才会出现在本地知识库。
    void documentCopied(const QString &title);
    // 讨论区里点「私信」，由 KbView 转给 ConnectionManagerView。
    void privateMessageRequested(qint64 userId, const QString &name);

private:
    void fetchList();
    void showDetail(const QString &id);
    void copyCurrent();
    void setStatus(const QString &text, bool isError = false);

    SyncClient *m_syncClient = nullptr;
    QString m_scope;
    int m_page = 1;
    QJsonArray m_documents;
    QString m_currentId;

    QLineEdit *m_searchEdit = nullptr;
    // 搜索去抖——每敲一个字符就发一次请求既吵又没必要，停下来才发。
    QTimer *m_searchDebounce = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_meta = nullptr;
    QTextBrowser *m_body = nullptr;
    QSplitter *m_detailSplitter = nullptr;
    KbDiscussionPanel *m_discussionPanel = nullptr;
    QPushButton *m_discussionButton = nullptr;
    QPushButton *m_copyButton = nullptr;
    QPushButton *m_prevButton = nullptr;
    QPushButton *m_nextButton = nullptr;
    QLabel *m_status = nullptr;
};
