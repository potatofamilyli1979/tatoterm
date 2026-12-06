#pragma once

#include <functional>

#include <QJsonObject>
#include <QVector>

#include "app/framelessdialog.h"
#include "core/snippet.h"

class SyncClient;
class KbDocumentStore;
class SnippetStore;
class TeamStore;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// 团队片段：读取"共享到团队的知识库文档"里带 tatoterm-snippet marker 的条目。
// 自己的共享片段从本地 KB store 读（服务端共享列表刻意排除 owner 自己），
// 别人的从 /api/kb/shared/?scope=team 现拉；不落本地。
class TeamSnippetsDialog : public FramelessDialog
{
    Q_OBJECT

public:
    using InsertHandler = std::function<bool(const QString &)>;

    TeamSnippetsDialog(SyncClient *syncClient, KbDocumentStore *kbStore, SnippetStore *snippetStore,
                       TeamStore *teamStore, InsertHandler insertHandler, QWidget *parent = nullptr);

private:
    struct Entry
    {
        QString id;
        QString title;
        QString owner;
        QString team;
        QString updated;
        bool own = false;
        bool loaded = false;
        QString body;
        Snippet snippet;
        bool valid = false;
    };

    void reload();
    void addOwnEntries();
    void fetchShared();
    void appendShared(const QJsonObject &payload);
    void showSelected();
    void loadSharedBody(const QString &id);
    void insertCurrent();
    void copyCurrent();
    void setStatus(const QString &text, bool error = false);
    Entry *entryFor(const QString &id);
    void setCurrent(Entry *entry);

    SyncClient *m_syncClient = nullptr;
    KbDocumentStore *m_kbStore = nullptr;
    SnippetStore *m_snippetStore = nullptr;
    TeamStore *m_teamStore = nullptr;
    InsertHandler m_insertHandler;

    QLineEdit *m_search = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_meta = nullptr;
    QLabel *m_description = nullptr;
    QLabel *m_status = nullptr;
    QPlainTextEdit *m_command = nullptr;
    QPushButton *m_insert = nullptr;
    QPushButton *m_copy = nullptr;
    QVector<Entry> m_entries;
    QString m_loadingId;
};
