#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "app/paletteentries.h"

class ProfileStore;
class KbDocumentStore;
class SnippetStore;
class QLineEdit;
class QListWidget;
class QListWidgetItem;

// Ctrl+K 全局命令面板：一个输入框搜连接、知识库文档和动作，Enter 直接执行。
//
// 跟原来的"快速连接"相比，连接那一部分完全复用 connectionmanager/searchquery
// 的 token 语义（group:/proto: + 自由词），知识库/动作按自由词匹配；结果的
// 合并、过滤、排序在 app/paletteentries.*（纯函数，有单测），这里只负责画。
// 以后加"命令片段"只要往 PaletteEntryKind 里加一路来源即可。
class CommandPaletteDialog : public FramelessDialog
{
    Q_OBJECT

public:
    enum class ResultKind { None, Connection, KnowledgeDocument, Snippet, Action };

    CommandPaletteDialog(ProfileStore *store, KbDocumentStore *kbStore, SnippetStore *snippetStore,
                         QVector<PaletteAction> actions, QWidget *parent = nullptr);

    ResultKind selectedKind() const { return m_selectedKind; }
    qint64 selectedProfileId() const { return m_selectedProfileId; }
    QString selectedDocumentId() const { return m_selectedDocumentId; }
    QString selectedSnippetId() const { return m_selectedSnippetId; }
    QString selectedActionId() const { return m_selectedActionId; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuild();
    void acceptCurrent();

    ProfileStore *m_store = nullptr;
    KbDocumentStore *m_kbStore = nullptr;
    SnippetStore *m_snippetStore = nullptr;
    QVector<PaletteAction> m_actions;
    QVector<PaletteEntry> m_entries;
    // 打开时各读一次，输入过程中不再扫：KbDocumentStore::listDocuments() 是
    // 目录扫描 + sidecar 解析，每敲一个字都扫一遍，文档一多输入就卡了。
    QVector<ConnectionProfile> m_profiles;
    QVector<KbDocument> m_documents;
    QVector<Snippet> m_snippets;
    QHash<qint64, QString> m_groupNames;

    QLineEdit *m_search = nullptr;
    QListWidget *m_list = nullptr;

    ResultKind m_selectedKind = ResultKind::None;
    qint64 m_selectedProfileId = 0;
    QString m_selectedDocumentId;
    QString m_selectedSnippetId;
    QString m_selectedActionId;
};
