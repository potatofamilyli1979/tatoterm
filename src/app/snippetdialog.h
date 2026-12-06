#pragma once

#include <functional>
#include <utility>

#include "app/framelessdialog.h"
#include "core/snippet.h"

class SnippetStore;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// 命令片段的管理窗口：左边列表、右边编辑表单，底部插入/复制/存到知识库。
// 插入和存知识库由调用方给回调——这个对话框不知道自己开在哪个会话上，
// 也不直接碰知识库/团队。
class SnippetDialog : public FramelessDialog
{
    Q_OBJECT

public:
    // 返回 false 表示当前没有可插入的终端（比如用户停在连接 tab）。
    using InsertHandler = std::function<bool(const QString &command)>;
    using KnowledgeBaseHandler = std::function<void(const Snippet &snippet)>;
    using TeamViewHandler = std::function<void()>;
    using TeamShareHandler = std::function<void(const Snippet &snippet)>;

    explicit SnippetDialog(SnippetStore *store, QWidget *parent = nullptr);

    void setInsertHandler(InsertHandler handler) { m_insertHandler = std::move(handler); }
    void setKnowledgeBaseHandler(KnowledgeBaseHandler handler) { m_knowledgeBaseHandler = std::move(handler); }
    void setTeamHandlers(TeamViewHandler viewHandler, TeamShareHandler shareHandler)
    {
        m_teamViewHandler = std::move(viewHandler);
        m_teamShareHandler = std::move(shareHandler);
    }

private:
    void reloadList();
    void loadSnippet(const QString &id);
    void newSnippet();
    void saveCurrent();
    void deleteCurrent();
    void insertCurrent();
    void copyCurrent();
    void exportCurrent();
    Snippet currentSnippet() const;
    void setStatus(const QString &text);
    void updateTeamButtons();

    SnippetStore *m_store = nullptr;
    InsertHandler m_insertHandler;
    KnowledgeBaseHandler m_knowledgeBaseHandler;
    TeamViewHandler m_teamViewHandler;
    TeamShareHandler m_teamShareHandler;
    QString m_currentId;

    QLineEdit *m_search = nullptr;
    QListWidget *m_list = nullptr;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_tags = nullptr;
    QLineEdit *m_description = nullptr;
    QPlainTextEdit *m_command = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_delete = nullptr;
    QPushButton *m_insert = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_shareTeam = nullptr;
};
