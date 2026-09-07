#pragma once

#include <QWidget>

#include "knowledgebase/kbdocument.h"

class KbDocumentStore;
class TeamStore;
class NormalTextEdit;
class MarkdownHighlighter;
class CodeHighlighter;
class QPlainTextEdit;
class QStackedWidget;
class QLineEdit;
class QLabel;
class QPushButton;
class QToolButton;
class QMenu;
class QTextTable;
class QTextBlockFormat;
class QImage;

// 知识库编辑器——标题/保存行 + 普通/源码 切换 + 标签行 + 编辑区 + 底部状态栏。
// 普通模式的编辑体验整个照搬 mdnote(NormalTextEdit + 格式化 action 都走右键
// 菜单，不做工具条格式化按钮，见 plan 里"实现过程中的范围调整")；源码模式是
// 纯 QPlainTextEdit + MarkdownHighlighter，标准右键菜单，这轮不额外做 markdown
// 语法插入菜单项。
class KbEditorView : public QWidget
{
    Q_OBJECT

public:
    // teamStore 给标题行"共享"按钮弹出的 ShareDialog 用(团队共享的团队下拉
    // 列表来源)——Phase 9 新增，不影响不涉及共享的既有调用路径。
    explicit KbEditorView(KbDocumentStore *store, TeamStore *teamStore, QWidget *parent = nullptr);

    QString currentDocumentId() const { return m_currentId; }

public slots:
    // focusTitle=true 用于"刚创建的新文档"(新建文档按钮/终端"保存到知识库")
    // ——光标直接落在标题框方便改名，是设计稿"新建文档"明确要求的行为；普通
    // 打开一篇已有文档(用户在列表里点)不传，不打断阅读焦点。
    void openDocument(const QString &id, bool focusTitle = false);
    void clearDocument(); // 空状态：没有文档被选中
    bool save();
    void showHint(const QString &text);

signals:
    // 保存成功后发一次，KbDocListPanel/KbCategoryPanel 靠这个 + store 的
    // documentsChanged() 一起刷新，不用等文件系统 watcher 的延迟。
    void documentSaved(const QString &id);

private:
    void buildUi();
    void createEditingActions();
    void extendContextMenu(QMenu *menu);
    void buildFormatMenu(QMenu *menu);
    void buildParagraphMenu(QMenu *menu);
    void updateHeadingActionsChecked();

    void setSourceMode(bool source);
    void switchToSource();
    void switchToNormal();
    QString normalToMarkdown() const;
    void postProcessNormalDocument();
    void restyleListBullets();

    void setHeadingLevel(int level);
    void toggleQuote();
    void toggleList(int listStyle);
    void insertHorizontalRule();
    void insertCodeBlockAction();
    void insertTableAction();
    void insertLinkAction();
    void insertImageAction();
    void insertParagraphAdjacent(bool above);
    void clearFormattingAction();
    void handlePastedImage(const QImage &image);

    void markDirty();
    void updateSaveState();
    void openShareDialog();
    void updateFooter();
    void rebuildTagsRow();
    void addTagPrompt();

    KbDocumentStore *m_store = nullptr;
    TeamStore *m_teamStore = nullptr;
    QString m_currentId;
    KbDocument m_meta;
    bool m_dirty = false;
    bool m_sourceMode = false;
    bool m_sourceEditedSinceSync = false;
    bool m_normalEditedSinceSync = false;

    QWidget *m_hintBar = nullptr;
    QLabel *m_hintLabel = nullptr;
    QLineEdit *m_titleEdit = nullptr;
    QLabel *m_saveStateLabel = nullptr;
    QPushButton *m_saveButton = nullptr;
    QPushButton *m_shareButton = nullptr;
    QToolButton *m_normalModeButton = nullptr;
    QToolButton *m_sourceModeButton = nullptr;
    QWidget *m_tagsRow = nullptr;

    QStackedWidget *m_modeStack = nullptr;
    NormalTextEdit *m_normalEdit = nullptr;
    QPlainTextEdit *m_sourceEdit = nullptr;
    MarkdownHighlighter *m_sourceHighlighter = nullptr;
    CodeHighlighter *m_codeHighlighter = nullptr;

    QLabel *m_footerLeftLabel = nullptr;
    QLabel *m_footerSyncLabel = nullptr;

    QAction *m_headingActions[6] = {};
    QAction *m_paragraphAction = nullptr;
    QAction *m_saveAction = nullptr;
    // 加粗/斜体/下划线——以前只在 buildFormatMenu() 里临时 new 一份塞进
    // 右键菜单，菜单关掉这个"快捷键"就跟着没了；现在提升成常驻 action
    // (createEditingActions() 里 addAction() 挂到 this 上)，才是真正随时
    // 生效的快捷键，也才能被 ShortcutRegistry 统一管理/改键。
    QAction *m_boldAction = nullptr;
    QAction *m_italicAction = nullptr;
    QAction *m_underlineAction = nullptr;
};
