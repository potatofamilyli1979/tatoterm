#include "knowledgebase/kbeditorview.h"

#include <QAction>
#include <QButtonGroup>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QSplitter>
#include <QStyle>
#include <QTextBlock>
#include <QTextList>
#include <QTextTable>
#include <QToolButton>
#include <QVBoxLayout>

#include "app/shortcutregistry.h"
#include "knowledgebase/codehighlighter.h"
#include "core/syncclient.h"
#include "knowledgebase/kbdiscussionpanel.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/markdownexporter.h"
#include "knowledgebase/markdownhighlighter.h"
#include "knowledgebase/normaltextedit.h"
#include "knowledgebase/sharedialog.h"
#include "style/theme.h"

namespace
{
void applyHeadingSpacing(QTextBlockFormat &fmt, int level)
{
    static const int topMargins[6] = {30, 24, 20, 16, 14, 12};
    static const int bottomMargins[6] = {12, 10, 8, 6, 6, 4};
    const int idx = qBound(1, level, 6) - 1;
    fmt.setTopMargin(topMargins[idx]);
    fmt.setBottomMargin(bottomMargins[idx]);
}

QWidget *makeDivider(QWidget *parent)
{
    auto *div = new QWidget(parent);
    div->setFixedWidth(1);
    div->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(div, [div]() { div->setStyleSheet(QStringLiteral("background: %1;").arg(theme::cssRgba(theme::dividerColor()))); });
    return div;
}
} // namespace

KbEditorView::KbEditorView(KbDocumentStore *store, TeamStore *teamStore, SyncClient *syncClient,
                           QWidget *parent)
    : QWidget(parent), m_store(store), m_teamStore(teamStore), m_syncClient(syncClient)
{
    buildUi();
    createEditingActions();
    clearDocument();
}

void KbEditorView::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 可选提示条(EditorHint)：这轮不接触发源，先建好留给 Phase 8b ----
    m_hintBar = new QWidget(this);
    m_hintBar->setAttribute(Qt::WA_StyledBackground, true);
    m_hintBar->setObjectName(QStringLiteral("EditorHint"));
    m_hintBar->setVisible(false);
    auto *hintLayout = new QHBoxLayout(m_hintBar);
    hintLayout->setContentsMargins(theme::kSpace3(), theme::kSpace2(), theme::kSpace3(), theme::kSpace2());
    m_hintLabel = new QLabel(m_hintBar);
    hintLayout->addWidget(m_hintLabel, 1);
    auto *hintClose = new QToolButton(m_hintBar);
    hintClose->setText(QStringLiteral("✕"));
    connect(hintClose, &QToolButton::clicked, m_hintBar, &QWidget::hide);
    hintLayout->addWidget(hintClose);
    root->addWidget(m_hintBar);

    // ---- 标题行 ----
    auto *titleRow = new QWidget(this);
    auto *titleLayout = new QHBoxLayout(titleRow);
    titleLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace2());
    titleLayout->setSpacing(theme::kSpace2());
    m_titleEdit = new QLineEdit(titleRow);
    m_titleEdit->setObjectName(QStringLiteral("EditorTitle"));
    m_titleEdit->setPlaceholderText(tr("未命名文档"));
    connect(m_titleEdit, &QLineEdit::textEdited, this, &KbEditorView::markDirty);
    connect(m_titleEdit, &QLineEdit::editingFinished, this, [this]() { save(); });
    titleLayout->addWidget(m_titleEdit, 1);
    m_saveStateLabel = new QLabel(titleRow);
    theme::styleDynamic(m_saveStateLabel, [this]() {
        m_saveStateLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent700().name()));
    });
    titleLayout->addWidget(m_saveStateLabel);
    m_shareButton = new QPushButton(tr("共享"), titleRow);
    theme::styleButton(m_shareButton, theme::ButtonVariant::Secondary);
    connect(m_shareButton, &QPushButton::clicked, this, &KbEditorView::openShareDialog);
    titleLayout->addWidget(m_shareButton);
    m_saveButton = new QPushButton(tr("保存"), titleRow);
    theme::styleButton(m_saveButton, theme::ButtonVariant::Secondary);
    connect(m_saveButton, &QPushButton::clicked, this, [this]() { save(); });
    titleLayout->addWidget(m_saveButton);
    // 删除是破坏性操作，放最右边、Ghost 样式；没有打开文档时整个编辑器
    // 被 setEnabled(false) 禁用（见 clearDocument()）。
    m_deleteButton = new QPushButton(tr("删除"), titleRow);
    theme::styleButton(m_deleteButton, theme::ButtonVariant::Ghost);
    m_deleteButton->setToolTip(tr("删除这篇文档"));
    connect(m_deleteButton, &QPushButton::clicked, this, [this]() {
        if (!m_currentId.isEmpty())
            emit deleteRequested(m_currentId);
    });
    titleLayout->addWidget(m_deleteButton);
    root->addWidget(titleRow);

    // ---- 模式切换 + 标签行 ----
    auto *toolRow = new QWidget(this);
    auto *toolLayout = new QHBoxLayout(toolRow);
    toolLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), theme::kSpace2());
    toolLayout->setSpacing(theme::kSpace3());

    auto *segmented = new QWidget(toolRow);
    segmented->setObjectName(QStringLiteral("Segmented"));
    auto *segmentedLayout = new QHBoxLayout(segmented);
    segmentedLayout->setContentsMargins(0, 0, 0, 0);
    segmentedLayout->setSpacing(0);
    auto *modeGroup = new QButtonGroup(this);
    modeGroup->setExclusive(true);
    m_normalModeButton = new QToolButton(segmented);
    m_normalModeButton->setText(tr("普通"));
    m_normalModeButton->setCheckable(true);
    m_normalModeButton->setChecked(true);
    m_sourceModeButton = new QToolButton(segmented);
    m_sourceModeButton->setText(tr("源码"));
    m_sourceModeButton->setCheckable(true);
    modeGroup->addButton(m_normalModeButton);
    modeGroup->addButton(m_sourceModeButton);
    segmentedLayout->addWidget(m_normalModeButton);
    segmentedLayout->addWidget(m_sourceModeButton);
    connect(m_normalModeButton, &QToolButton::clicked, this, [this]() { setSourceMode(false); });
    connect(m_sourceModeButton, &QToolButton::clicked, this, [this]() { setSourceMode(true); });
    toolLayout->addWidget(segmented);

    toolLayout->addWidget(makeDivider(toolRow));

    m_tagsRow = new QWidget(toolRow);
    auto *tagsLayout = new QHBoxLayout(m_tagsRow);
    tagsLayout->setContentsMargins(0, 0, 0, 0);
    tagsLayout->setSpacing(theme::kSpace1());
    toolLayout->addWidget(m_tagsRow);

    toolLayout->addStretch(1);
    root->addWidget(toolRow);

    // ---- 内容区 ----
    m_modeStack = new QStackedWidget(this);
    m_normalEdit = new NormalTextEdit(m_modeStack);
    m_normalEdit->setObjectName(QStringLiteral("EditorPreview"));
    m_codeHighlighter = new CodeHighlighter(m_normalEdit->document());
    connect(m_normalEdit, &NormalTextEdit::textChanged, this, [this]() {
        m_normalEditedSinceSync = true;
        markDirty();
    });
    connect(m_normalEdit, &NormalTextEdit::imagePasted, this, &KbEditorView::handlePastedImage);
    connect(m_normalEdit, &NormalTextEdit::richContentPasted, this, &KbEditorView::postProcessNormalDocument);
    connect(m_normalEdit, &NormalTextEdit::cursorPositionChanged, this, &KbEditorView::updateFooter);
    m_normalEdit->setContextMenuBuilder([this](QMenu *menu) { extendContextMenu(menu); });
    m_modeStack->addWidget(m_normalEdit);

    m_sourceEdit = new QPlainTextEdit(m_modeStack);
    m_sourceEdit->setObjectName(QStringLiteral("EditorSource"));
    m_sourceHighlighter = new MarkdownHighlighter(m_sourceEdit->document());
    connect(m_sourceEdit, &QPlainTextEdit::textChanged, this, [this]() {
        m_sourceEditedSinceSync = true;
        markDirty();
    });
    connect(m_sourceEdit, &QPlainTextEdit::cursorPositionChanged, this, &KbEditorView::updateFooter);
    m_modeStack->addWidget(m_sourceEdit);

    // 正文和讨论区上下分栏；讨论区默认收起，点底部的「讨论」才展开——不打开
    // 讨论的人看到的界面跟以前一模一样，不会被一块空面板占掉正文高度。
    m_contentSplitter = new QSplitter(Qt::Vertical, this);
    m_contentSplitter->setChildrenCollapsible(false);
    m_contentSplitter->addWidget(m_modeStack);
    m_discussionPanel = new KbDiscussionPanel(m_syncClient, m_contentSplitter);
    m_discussionPanel->setVisible(false);
    m_contentSplitter->addWidget(m_discussionPanel);
    m_contentSplitter->setStretchFactor(0, 1);
    m_contentSplitter->setStretchFactor(1, 0);
    connect(m_discussionPanel, &KbDiscussionPanel::privateMessageRequested, this,
            &KbEditorView::privateMessageRequested);
    root->addWidget(m_contentSplitter, 1);

    // ---- 底部状态栏 ----
    auto *footer = new QWidget(this);
    footer->setFixedHeight(28);
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    m_footerLeftLabel = new QLabel(footer);
    m_footerLeftLabel->setFont(theme::monoFont(9));
    theme::styleDynamic(m_footerLeftLabel, [this]() {
        m_footerLeftLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    footerLayout->addWidget(m_footerLeftLabel, 1);
    m_discussionButton = new QPushButton(tr("讨论"), footer);
    theme::styleButton(m_discussionButton, theme::ButtonVariant::Ghost);
    m_discussionButton->setFixedHeight(22);
    m_discussionButton->setEnabled(false);
    m_discussionButton->setToolTip(tr("展开/收起文档讨论区"));
    connect(m_discussionButton, &QPushButton::clicked, this, &KbEditorView::toggleDiscussionPanel);
    footerLayout->addWidget(m_discussionButton);
    m_footerSyncLabel = new QLabel(footer);
    m_footerSyncLabel->setFont(theme::monoFont(9));
    theme::styleDynamic(m_footerSyncLabel, [this]() {
        m_footerSyncLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent700().name()));
    });
    footerLayout->addWidget(m_footerSyncLabel);
    root->addWidget(footer);
}

// ---- 格式化 action：普通模式全部走右键菜单，照搬 mdnote
// EditorArea::createEditingActions() 的手法(直接操作 QTextCursor/
// QTextCharFormat)，只是不再挂到工具条按钮上，改成 extendContextMenu() 里
// 组装进右键菜单。----
void KbEditorView::createEditingActions()
{
    auto &registry = ShortcutRegistry::instance();

    m_saveAction = new QAction(this);
    m_saveAction->setShortcut(registry.current(QStringLiteral("kb.save")));
    m_saveAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_saveAction, &QAction::triggered, this, [this]() { save(); });
    addAction(m_saveAction);

    // 加粗/斜体/下划线以前是 buildFormatMenu() 里的临时局部 QAction，只有
    // 右键菜单开着的时候才算数；提升成这里的常驻成员，addAction() 挂到
    // this 上，才是真正随时生效的快捷键(跟 saveAction 现在的写法一致)。
    m_boldAction = new QAction(tr("粗体"), this);
    m_boldAction->setShortcut(registry.current(QStringLiteral("kb.bold")));
    m_boldAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_boldAction, &QAction::triggered, this, [this]() {
        QTextCursor cursor = m_normalEdit->textCursor();
        QTextCharFormat fmt;
        fmt.setFontWeight(cursor.charFormat().fontWeight() == QFont::Bold ? QFont::Normal : QFont::Bold);
        cursor.mergeCharFormat(fmt);
    });
    addAction(m_boldAction);

    m_italicAction = new QAction(tr("斜体"), this);
    m_italicAction->setShortcut(registry.current(QStringLiteral("kb.italic")));
    m_italicAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_italicAction, &QAction::triggered, this, [this]() {
        QTextCursor cursor = m_normalEdit->textCursor();
        QTextCharFormat fmt;
        fmt.setFontItalic(!cursor.charFormat().fontItalic());
        cursor.mergeCharFormat(fmt);
    });
    addAction(m_italicAction);

    m_underlineAction = new QAction(tr("下划线"), this);
    m_underlineAction->setShortcut(registry.current(QStringLiteral("kb.underline")));
    m_underlineAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(m_underlineAction, &QAction::triggered, this, [this]() {
        QTextCursor cursor = m_normalEdit->textCursor();
        QTextCharFormat fmt;
        fmt.setFontUnderline(!cursor.charFormat().fontUnderline());
        cursor.mergeCharFormat(fmt);
    });
    addAction(m_underlineAction);

    connect(&registry, &ShortcutRegistry::shortcutChanged, this,
            [this](const QString &id, const QKeySequence &seq) {
                if (id == QStringLiteral("kb.save"))
                    m_saveAction->setShortcut(seq);
                else if (id == QStringLiteral("kb.bold"))
                    m_boldAction->setShortcut(seq);
                else if (id == QStringLiteral("kb.italic"))
                    m_italicAction->setShortcut(seq);
                else if (id == QStringLiteral("kb.underline"))
                    m_underlineAction->setShortcut(seq);
            });

    for (int i = 0; i < 6; ++i) {
        const int level = i + 1;
        auto *action = new QAction(tr("标题 %1").arg(level), this);
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, [this, level]() { setHeadingLevel(level); });
        m_headingActions[i] = action;
    }
    m_paragraphAction = new QAction(tr("正文"), this);
    m_paragraphAction->setCheckable(true);
    connect(m_paragraphAction, &QAction::triggered, this, [this]() { setHeadingLevel(0); });
}

void KbEditorView::extendContextMenu(QMenu *menu)
{
    buildFormatMenu(menu);

    menu->addSeparator();
    menu->addAction(tr("引用"), this, &KbEditorView::toggleQuote);
    menu->addAction(tr("有序列表"), this, [this]() { toggleList(QTextListFormat::ListDecimal); });
    menu->addAction(tr("无序列表"), this, [this]() { toggleList(QTextListFormat::ListDisc); });

    menu->addSeparator();
    QMenu *paragraphMenu = menu->addMenu(tr("段落"));
    buildParagraphMenu(paragraphMenu);

    QMenu *insertMenu = menu->addMenu(tr("插入"));
    insertMenu->addAction(tr("图片"), this, &KbEditorView::insertImageAction);
    insertMenu->addAction(tr("分割线"), this, &KbEditorView::insertHorizontalRule);
    insertMenu->addAction(tr("表格"), this, &KbEditorView::insertTableAction);
    insertMenu->addAction(tr("代码块"), this, &KbEditorView::insertCodeBlockAction);
    insertMenu->addSeparator();
    insertMenu->addAction(tr("上方新段落"), this, [this]() { insertParagraphAdjacent(true); });
    insertMenu->addAction(tr("下方新段落"), this, [this]() { insertParagraphAdjacent(false); });
}

void KbEditorView::buildFormatMenu(QMenu *menu)
{
    // 复用 createEditingActions() 里已经建好的常驻 action，不再各自 new 一份
    // 局部的——那样菜单一关这份局部 action 就跟着销毁，快捷键也就只在菜单
    // 开着时才算数，见头文件 m_boldAction 等成员的注释。QAction 只要设了
    // setShortcut()，Qt 会自动在菜单项右侧显示对应的按键文本，不需要再手写
    // "\tCtrl+B" 这种制表符 hack。
    menu->addAction(m_boldAction);
    menu->addAction(m_italicAction);
    menu->addAction(m_underlineAction);
    menu->addAction(tr("删除线"), this, [this]() {
        QTextCursor cursor = m_normalEdit->textCursor();
        QTextCharFormat fmt;
        fmt.setFontStrikeOut(!cursor.charFormat().fontStrikeOut());
        cursor.mergeCharFormat(fmt);
    });
    menu->addAction(tr("行内代码"), this, [this]() {
        QTextCursor cursor = m_normalEdit->textCursor();
        // 行内代码是字符级格式，天然不能跨段落——选区如果跨了多行(多个
        // block)，用户十有八九是想要一个 ``` 围栏代码块，不是给每一行各套
        // 一对反引号；这种情况直接转去 insertCodeBlockAction() 的选区转换
        // 逻辑，不强行按字面意思执行一个大概率不是用户想要的结果。
        if (cursor.hasSelection() && cursor.document()->findBlock(cursor.selectionStart()) !=
                                          cursor.document()->findBlock(cursor.selectionEnd())) {
            insertCodeBlockAction();
            return;
        }
        const bool isCode = cursor.charFormat().fontFixedPitch();
        QTextCharFormat fmt;
        fmt.setFontFixedPitch(!isCode);
        fmt.setFontFamilies(isCode ? QStringList() : QStringList{QStringLiteral("monospace")});
        fmt.setBackground(isCode ? QBrush(Qt::NoBrush) : QBrush(QColor(128, 128, 128, 60)));
        cursor.mergeCharFormat(fmt);
    });

    menu->addSeparator();
    menu->addAction(tr("链接"), this, &KbEditorView::insertLinkAction);

    menu->addSeparator();
    menu->addAction(tr("清除格式"), this, &KbEditorView::clearFormattingAction);
}

void KbEditorView::buildParagraphMenu(QMenu *menu)
{
    updateHeadingActionsChecked();
    for (QAction *action : m_headingActions)
        menu->addAction(action);
    menu->addAction(m_paragraphAction);
    menu->addSeparator();
    menu->addAction(tr("提升标题级别"), this, [this]() {
        const int level = m_normalEdit->textCursor().blockFormat().headingLevel();
        if (level > 1)
            setHeadingLevel(level - 1);
    });
    menu->addAction(tr("降低标题级别"), this, [this]() {
        const int level = m_normalEdit->textCursor().blockFormat().headingLevel();
        setHeadingLevel(level == 0 ? 1 : qMin(level + 1, 6));
    });
}

void KbEditorView::updateHeadingActionsChecked()
{
    const int currentLevel = m_normalEdit->textCursor().blockFormat().headingLevel();
    for (int i = 0; i < 6; ++i)
        m_headingActions[i]->setChecked(currentLevel == i + 1);
    m_paragraphAction->setChecked(currentLevel == 0);
}

// ---- 打开/新建/保存 ----

void KbEditorView::openDocument(const QString &id, bool focusTitle)
{
    // **只在真有未保存改动时才保存上一篇。** 以前这里是无条件 save()，而 save() 会把
    // sidecar 的 updatedAt 打成"现在"——于是"点开另一篇"这个纯读取动作，反而把上一篇
    // 的修改时间刷新了。列表默认按修改时间倒序，保存完又 emit documentSaved -> 列表
    // refresh()，结果就是：点第一条打开 A，上一篇 B 被刷新跳到第一条；再点第一条其实是
    // B，又把 A 刷新跳回来——两篇文档在第一条位置反复互换(用户报的就是这个)。
    // 顺带还会让这两篇一直显示成"待同步"(unsynced() 看 updatedAt > syncedAt)、每轮同步
    // 都被重新上传一次。
    if (!m_currentId.isEmpty() && m_currentId != id && m_dirty)
        save();

    m_currentId = id;
    m_meta = KbDocument{};
    syncMetaFromStore();

    setEnabled(true);
    m_titleEdit->blockSignals(true);
    m_titleEdit->setText(m_meta.title);
    m_titleEdit->blockSignals(false);

    // 必须在 setMarkdown() 之前设——setMarkdown() 会立刻触发文档里每个图片
    // 引用的 loadResource() 调用，晚设的话这次加载就会拿不到 base dir、图片
    // 解析失败(要等下一次不相关的 repaint 才可能重新触发加载)。
    m_normalEdit->setResourceBaseDir(m_store->rootDir());

    const QString markdown = m_store->loadBody(id);
    m_sourceEdit->blockSignals(true);
    m_sourceEdit->setPlainText(markdown);
    m_sourceEdit->blockSignals(false);
    m_normalEdit->blockSignals(true);
    m_normalEdit->setMarkdown(markdown);
    postProcessNormalDocument();
    m_normalEdit->rescaleImages();
    m_normalEdit->blockSignals(false);

    m_sourceEditedSinceSync = m_sourceMode;
    m_normalEditedSinceSync = !m_sourceMode;
    m_dirty = false;
    rebuildTagsRow();
    updateSaveState();
    updateFooter();

    if (focusTitle) {
        m_titleEdit->setFocus();
        m_titleEdit->selectAll();
    }
}

void KbEditorView::toggleDiscussionPanel()
{
    if (m_discussionPanel == nullptr)
        return;
    const bool show = !m_discussionPanel->isVisible();
    m_discussionPanel->setVisible(show);
    m_discussionButton->setText(show ? tr("收起讨论") : tr("讨论"));
    if (show) {
        const int total = m_contentSplitter->height();
        int bottom = qMin(260, qMax(120, total / 2));
        m_contentSplitter->setSizes({qMax(80, total - bottom), bottom});
        m_discussionPanel->refresh();
    }
}

void KbEditorView::syncMetaFromStore()
{
    if (m_currentId.isEmpty())
        return;
    for (const KbDocument &d : m_store->listDocuments()) {
        if (d.id == m_currentId) {
            m_meta = d;
            if (m_discussionPanel != nullptr) {
                m_discussionPanel->setDocumentId(m_meta.serverId);
                if (m_discussionButton != nullptr)
                    m_discussionButton->setEnabled(true);
            }
            return;
        }
    }
}

void KbEditorView::refreshFromStoreIfUnmodified()
{
    // 先刷一次底部同步状态：push 成功只把 syncedAt 往前推、不改 updatedAt，
    // 下面那些"内容有没有变"的判断会直接早退，但标签必须跟着变。
    refreshSyncState();
    if (m_currentId.isEmpty() || m_dirty)
        return; // 没有打开文档，或者有没保存的改动——不动它
    for (const KbDocument &d : m_store->listDocuments()) {
        if (d.id != m_currentId)
            continue;
        // 只在 store 里那份真的更新过时才重载。平时一轮同步什么都没改，
        // 这条判断就挡住了任何重建（不然每 5 分钟自动同步一到，光标/滚动
        // 位置就被顶回开头）。
        // serverId 可能在这期间从空变成"已同步"（updatedAt 不一定变），
        // 讨论区要跟着解锁，不能非要关掉再打开才认。
        if (m_meta.serverId != d.serverId) {
            m_meta.serverId = d.serverId;
            if (m_discussionPanel != nullptr)
                m_discussionPanel->setDocumentId(d.serverId);
            if (m_discussionButton != nullptr)
                m_discussionButton->setEnabled(true);
        }
        if (d.updatedAt <= m_meta.updatedAt)
            return;
        // 标题也可能被远端改过，openDocument() 会把标题框和正文一起重读，
        // 顺带把 m_meta 换成最新那份（见 syncMetaFromStore()）。
        openDocument(m_currentId, false);
        return;
    }
    // 循环里没命中：这篇文档在本地已经不存在了（远端删掉后被 pull 落地）。
    // 不在这里 clearDocument()——用户可能还想把屏幕上的内容拷走，而且直接清空
    // 比放着不动更突兀；列表里已经看不到它了，下次点别的文档自然会切走。
}

void KbEditorView::clearDocument()
{
    m_currentId.clear();
    m_meta = KbDocument{};
    setEnabled(false);
    // 没有文档打开时不应该有任何图片在渲染，清空 base dir 只是让状态干净、
    // 不留上一篇文档的根目录——不清空也不会真正出错(没有 markdown 内容可加载)。
    m_normalEdit->setResourceBaseDir(QString());
    m_titleEdit->clear();
    m_sourceEdit->blockSignals(true);
    m_sourceEdit->clear();
    m_sourceEdit->blockSignals(false);
    m_normalEdit->blockSignals(true);
    m_normalEdit->clear();
    m_normalEdit->blockSignals(false);
    m_dirty = false;
    if (m_discussionPanel != nullptr) {
        m_discussionPanel->setDocumentId(QString());
        m_discussionPanel->setVisible(false);
    }
    if (m_discussionButton != nullptr) {
        m_discussionButton->setText(tr("讨论"));
        m_discussionButton->setEnabled(false);
    }
    rebuildTagsRow();
    updateSaveState();
    updateFooter();
}

bool KbEditorView::save()
{
    if (m_currentId.isEmpty())
        return false;
    const QString markdown = m_sourceMode ? m_sourceEdit->toPlainText() : normalToMarkdown();
    if (!m_store->saveBody(m_currentId, markdown))
        return false;
    m_meta.title = m_titleEdit->text();
    if (!m_store->updateMetadata(m_currentId, m_meta))
        return false;
    // 标题/正文写盘时 sidecar 的 updatedAt 被打新了，手里这份得跟着更新——
    // 不然下一次 refreshFromStoreIfUnmodified() 会把我们自己的保存当成
    // "远端改过"，白白重载一遍。
    syncMetaFromStore();
    m_dirty = false;
    updateSaveState();
    emit documentSaved(m_currentId);
    return true;
}

void KbEditorView::openShareDialog()
{
    if (m_currentId.isEmpty())
        return;
    ShareDialog dialog(m_teamStore, m_meta.title.isEmpty() ? tr("未命名文档") : m_meta.title, m_meta,
                        this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_meta.shareScope = dialog.selectedScope();
    m_meta.sharedTeamId = dialog.selectedTeamId();
    m_meta.sharedEditable = dialog.selectedEditable();
    m_store->updateMetadata(m_currentId, m_meta);
    // doSave() 那条路径改完 emit documentSaved() 触发 KbView::refresh()(列表
    // 共享标记/分类面板"团队共享"·"公开共享"计数都靠这个刷新)，这里之前漏发了
    // ——数据其实已经正确写盘，只是界面上看起来"选了跟没选一样"。
    emit documentSaved(m_currentId);
}

void KbEditorView::showHint(const QString &text)
{
    m_hintLabel->setText(text);
    m_hintBar->setVisible(!text.isEmpty());
}

// ---- 模式切换(仿 EditorArea::setSourceMode()/switchToSource()/switchToNormal()，
// 按比例估算保留光标位置 + 懒同步脏标记) ----

void KbEditorView::setSourceMode(bool source)
{
    if (source == m_sourceMode)
        return;

    QTextDocument *oldDoc = source ? m_normalEdit->document() : m_sourceEdit->document();
    const int oldPosition = source ? m_normalEdit->textCursor().position() : m_sourceEdit->textCursor().position();
    const int oldLength = qMax(1, oldDoc->characterCount() - 1);
    const qreal fraction = qBound(0.0, qreal(oldPosition) / qreal(oldLength), 1.0);

    if (source)
        switchToSource();
    else
        switchToNormal();

    m_sourceMode = source;
    m_modeStack->setCurrentWidget(source ? static_cast<QWidget *>(m_sourceEdit) : static_cast<QWidget *>(m_normalEdit));
    m_normalModeButton->setChecked(!source);
    m_sourceModeButton->setChecked(source);

    QTextDocument *newDoc = source ? m_sourceEdit->document() : m_normalEdit->document();
    const int newLength = qMax(1, newDoc->characterCount() - 1);
    const int newPosition = qBound(0, qRound(fraction * newLength), newLength);
    if (source) {
        QTextCursor cursor = m_sourceEdit->textCursor();
        cursor.setPosition(newPosition);
        m_sourceEdit->setTextCursor(cursor);
        m_sourceEdit->ensureCursorVisible();
    } else {
        QTextCursor cursor = m_normalEdit->textCursor();
        cursor.setPosition(newPosition);
        m_normalEdit->setTextCursor(cursor);
        m_normalEdit->ensureCursorVisible();
    }
    updateFooter();
}

void KbEditorView::switchToSource()
{
    if (!m_normalEditedSinceSync)
        return;
    const QString markdown = normalToMarkdown();
    m_sourceEdit->blockSignals(true);
    m_sourceEdit->setPlainText(markdown);
    m_sourceEdit->blockSignals(false);
    m_normalEditedSinceSync = false;
}

void KbEditorView::switchToNormal()
{
    if (!m_sourceEditedSinceSync)
        return;
    const QString markdown = m_sourceEdit->toPlainText();
    m_normalEdit->blockSignals(true);
    m_normalEdit->setMarkdown(markdown);
    postProcessNormalDocument();
    m_normalEdit->rescaleImages();
    m_normalEdit->blockSignals(false);
    m_sourceEditedSinceSync = false;
}

QString KbEditorView::normalToMarkdown() const
{
    return exportMarkdown(m_normalEdit->document());
}

// ---- setMarkdown() 导入结果的后处理(仿
// EditorArea::postProcessNormalDocument())：给代码块补画框需要的属性/边距、
// 标题补间距、列表按嵌套深度换项目符号、表格套用隔行底色。----
void KbEditorView::postProcessNormalDocument()
{
    QTextDocument *doc = m_normalEdit->document();
    static const QColor codeFg(220, 220, 220);

    QList<bool> isCodeLine;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next())
        isCodeLine.append(block.blockFormat().nonBreakableLines());

    QString currentCodeLanguage;
    int index = 0;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next(), ++index) {
        if (!isCodeLine[index])
            continue;
        const bool isFirstLine = index == 0 || !isCodeLine[index - 1];
        const bool isLastLine = index == isCodeLine.size() - 1 || !isCodeLine[index + 1];
        if (isFirstLine)
            currentCodeLanguage = block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage);

        QTextBlockFormat fmt = block.blockFormat();
        fmt.setNonBreakableLines(false);
        fmt.setProperty(QTextFormat::BlockCodeFence, QStringLiteral("`"));
        // 不在这里给 block 本身设背景——背景完全交给
        // NormalTextEdit::paintEvent() 的叠加绘制(整段代码块画一个带内边距的
        // 连续大盒子)。之前两边都设成同一个颜色，看起来是"多此一举的兜底"，
        // 实际效果是每一行自己的窄背景盖在叠加大盒子上面，把本该连续、带
        // 左右上下内边距的一个盒子切成了一条一条紧贴文字、零内边距的独立
        // 色块(实测截图确认过)。
        fmt.setLeftMargin(18);
        fmt.setRightMargin(18);
        fmt.setTopMargin(isFirstLine ? 48 : 0);
        fmt.setBottomMargin(isLastLine ? 48 : 0);
        fmt.setProperty(CodeHighlighter::kLanguageProperty, currentCodeLanguage);
        QTextCursor blockCursor(block);
        blockCursor.setBlockFormat(fmt);

        blockCursor.select(QTextCursor::LineUnderCursor);
        QTextCharFormat cfmt;
        cfmt.setForeground(codeFg);
        blockCursor.mergeCharFormat(cfmt);
    }
    m_codeHighlighter->rehighlight();

    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        const int level = block.blockFormat().headingLevel();
        if (level <= 0)
            continue;
        QTextBlockFormat fmt = block.blockFormat();
        applyHeadingSpacing(fmt, level);
        QTextCursor blockCursor(block);
        blockCursor.setBlockFormat(fmt);
    }

    restyleListBullets();

    QTextFrame *root = doc->rootFrame();
    for (QTextFrame::iterator it = root->begin(); !it.atEnd(); ++it) {
        if (auto *table = qobject_cast<QTextTable *>(it.currentFrame()))
            m_normalEdit->restyleTable(table);
    }

    doc->markContentsDirty(0, doc->characterCount());
}

void KbEditorView::restyleListBullets()
{
    QTextDocument *doc = m_normalEdit->document();
    QSet<QTextList *> visited;
    static const QTextListFormat::Style depthStyles[3] = {QTextListFormat::ListDisc, QTextListFormat::ListCircle,
                                                            QTextListFormat::ListSquare};
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        QTextList *list = block.textList();
        if (!list || visited.contains(list))
            continue;
        visited.insert(list);

        QTextListFormat listFmt = list->format();
        if (listFmt.style() != QTextListFormat::ListDisc && listFmt.style() != QTextListFormat::ListCircle &&
            listFmt.style() != QTextListFormat::ListSquare)
            continue;
        const int depthIndex = qBound(0, listFmt.indent() - 1, 2);
        if (listFmt.style() != depthStyles[depthIndex]) {
            listFmt.setStyle(depthStyles[depthIndex]);
            list->setFormat(listFmt);
        }
    }
}

// ---- 各个格式化/插入 action 的具体实现，逐个照搬 EditorArea 对应方法 ----

void KbEditorView::setHeadingLevel(int level)
{
    QTextCursor cursor = m_normalEdit->textCursor();
    QTextBlockFormat bfmt = cursor.blockFormat();
    bfmt.setHeadingLevel(level);
    if (level > 0)
        applyHeadingSpacing(bfmt, level);
    cursor.mergeBlockFormat(bfmt);

    static const qreal sizeScale[] = {1.0, 1.8, 1.5, 1.3, 1.15, 1.05, 1.0};
    QTextCursor blockCursor(cursor.block());
    blockCursor.select(QTextCursor::LineUnderCursor);
    QTextCharFormat cfmt;
    cfmt.setFontWeight(level > 0 ? QFont::Bold : QFont::Normal);
    cfmt.setFontPointSize(QFontInfo(m_normalEdit->font()).pointSizeF() * sizeScale[level]);
    blockCursor.mergeCharFormat(cfmt);
}

void KbEditorView::toggleQuote()
{
    QTextCursor cursor = m_normalEdit->textCursor();
    QTextBlockFormat fmt = cursor.blockFormat();
    const bool isQuote = fmt.intProperty(QTextFormat::BlockQuoteLevel) > 0;
    fmt.setProperty(QTextFormat::BlockQuoteLevel, isQuote ? 0 : 1);
    fmt.setLeftMargin(isQuote ? 0 : 40);
    cursor.mergeBlockFormat(fmt);
}

void KbEditorView::toggleList(int listStyle)
{
    QTextCursor cursor = m_normalEdit->textCursor();
    QTextListFormat fmt;
    fmt.setStyle(static_cast<QTextListFormat::Style>(listStyle));
    cursor.createList(fmt);
    restyleListBullets();
}

void KbEditorView::insertHorizontalRule()
{
    QTextCursor cursor = m_normalEdit->textCursor();
    cursor.insertHtml(QStringLiteral("<hr>"));
}

void KbEditorView::insertCodeBlockAction()
{
    QTextCursor cursor = m_normalEdit->textCursor();

    // 问一下语言(可以留空跳过)——语法高亮靠 CodeHighlighter 读
    // kLanguageProperty，这个属性平时是 postProcessNormalDocument() 从
    // 已经带 ```python 这种围栏语言标记的导入内容里解析出来的；手动插入/
    // 转换选区这条路径没有源文本可解析，不问一声就永远拿不到语言、永远没有
    // 高亮。留空 = 不高亮，跟 mdnote 原本"不问、永远没有语言"这条路径比是
    // 纯增量，不会让原来能高亮的场景变得不高亮。
    bool ok = false;
    const QString language =
        QInputDialog::getText(this, tr("代码块语言"),
                               tr("语言(可留空，用于语法高亮，如 python/javascript)："), QLineEdit::Normal,
                               QString(), &ok);
    if (!ok)
        return;

    QTextBlockFormat bfmt;
    bfmt.setProperty(QTextFormat::BlockCodeFence, QStringLiteral("`"));
    bfmt.setProperty(QTextFormat::BlockCodeLanguage, language);
    if (!language.trimmed().isEmpty())
        bfmt.setProperty(CodeHighlighter::kLanguageProperty, language.trimmed());
    // 背景不在这里设——原因见 postProcessNormalDocument() 里的同款注释，
    // 完全交给 NormalTextEdit::paintEvent() 的叠加大盒子，边距在这里(左右
    // 12/上下按首尾行给 48，中间行 0)只是给盒子内边距让位，不是背景本身。
    bfmt.setLeftMargin(18);
    bfmt.setRightMargin(18);
    QTextCharFormat cfmt;
    cfmt.setFontFixedPitch(true);
    cfmt.setFontFamilies({QStringLiteral("monospace")});
    cfmt.setForeground(QColor(220, 220, 220));

    if (cursor.hasSelection()) {
        // 把选中的(可能多行)文字整段转成一个围栏代码块——不是 mdnote 原来
        // "行内代码"那种逐行套反引号(那是字符级格式，天然按段落切开，多行
        // 选区会变成一行一个 `code`，不是一个 ```块)。QTextCursor::
        // selectedText() 用 U+2029 表示选区里的换行，不是 '\n'，要按这个
        // 字符切分才能还原出真正的行，再各自起一个新 block 并统一打上
        // BlockCodeFence，导出时(MarkdownExporter)连续打了这个属性的 block
        // 会合并成一个 ``` 围栏，不是逐行各自围栏。
        const QString text = cursor.selectedText();
        const QStringList lines = text.split(QChar(0x2029));
        cursor.removeSelectedText();
        for (int i = 0; i < lines.size(); ++i) {
            QTextBlockFormat lineFmt = bfmt;
            lineFmt.setTopMargin(i == 0 ? 48 : 0);
            lineFmt.setBottomMargin(i == lines.size() - 1 ? 48 : 0);
            if (i > 0)
                cursor.insertBlock(lineFmt, cfmt);
            else
                cursor.setBlockFormat(lineFmt);
            cursor.insertText(lines.at(i), cfmt);
        }
    } else {
        bfmt.setTopMargin(48);
        bfmt.setBottomMargin(48);
        cursor.insertBlock(bfmt, cfmt);
    }
    m_normalEdit->setTextCursor(cursor);
    if (!language.trimmed().isEmpty())
        m_codeHighlighter->rehighlight();
}

void KbEditorView::insertTableAction()
{
    bool ok = false;
    const int cols = QInputDialog::getInt(this, tr("插入表格"), tr("列数："), 3, 1, 20, 1, &ok);
    if (!ok)
        return;
    const int rows = QInputDialog::getInt(this, tr("插入表格"), tr("行数："), 3, 1, 50, 1, &ok);
    if (!ok)
        return;

    QTextCursor cursor = m_normalEdit->textCursor();
    QTextTableFormat fmt;
    fmt.setBorder(1);
    fmt.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    fmt.setBorderBrush(QColor(180, 180, 180));
    fmt.setCellPadding(4);
    fmt.setCellSpacing(0);
    fmt.setWidth(QTextLength(QTextLength::PercentageLength, 100));

    QTextTable *table = cursor.insertTable(rows, cols, fmt);
    for (int row = 0; row < rows; ++row)
        for (int col = 0; col < cols; ++col)
            table->cellAt(row, col).firstCursorPosition().insertText(QStringLiteral(" "));
    m_normalEdit->restyleTable(table);
    m_normalEdit->setTextCursor(cursor);
}

void KbEditorView::insertLinkAction()
{
    bool ok = false;
    const QString url =
        QInputDialog::getText(this, tr("插入链接"), tr("链接地址："), QLineEdit::Normal,
                               QStringLiteral("https://"), &ok);
    if (!ok || url.trimmed().isEmpty())
        return;

    QTextCursor cursor = m_normalEdit->textCursor();
    QTextCharFormat fmt;
    fmt.setAnchor(true);
    fmt.setAnchorHref(url.trimmed());
    fmt.setForeground(theme::accent());
    fmt.setFontUnderline(true);
    if (cursor.hasSelection()) {
        cursor.mergeCharFormat(fmt);
    } else {
        cursor.insertText(url.trimmed(), fmt);
        m_normalEdit->setTextCursor(cursor);
    }
}

void KbEditorView::insertImageAction()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("插入图片"), QString(),
                                                        tr("图片文件 (*.png *.jpg *.jpeg *.gif *.bmp *.webp)"));
    if (path.isEmpty())
        return;
    const QImage image(path);
    if (image.isNull())
        return;
    QTextCursor cursor = m_normalEdit->textCursor();
    cursor.insertImage(image, path);
    m_normalEdit->rescaleImages();
}

void KbEditorView::insertParagraphAdjacent(bool above)
{
    QTextCursor cursor = m_normalEdit->textCursor();
    cursor.movePosition(above ? QTextCursor::StartOfBlock : QTextCursor::EndOfBlock);
    cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
    if (above)
        cursor.movePosition(QTextCursor::PreviousBlock);
    m_normalEdit->setTextCursor(cursor);
}

void KbEditorView::clearFormattingAction()
{
    QTextCursor cursor = m_normalEdit->textCursor();
    if (!cursor.hasSelection())
        return;
    cursor.setCharFormat(QTextCharFormat());
    cursor.setBlockFormat(QTextBlockFormat());
}

void KbEditorView::handlePastedImage(const QImage &image)
{
    if (image.isNull() || m_currentId.isEmpty())
        return;
    // 按文档分目录存(kb 根目录下 attachments/<docId>/)，对应服务端按文档存储
    // 的路径(kb/{owner_id}/{document_id}/{attachment_id}.{ext})——同步时整篇
    // 文档的附件天然聚在一起，不用额外靠文件名前缀关联文档。
    const QString dir = m_store->attachmentsDirFor(m_currentId);
    QDir().mkpath(dir);
    const QString fileName =
        QStringLiteral("pasted-%1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmsszzz")));
    const QString absolutePath = QDir(dir).filePath(fileName);
    if (!image.save(absolutePath, "PNG"))
        return;
    // 插入的是相对于知识库根目录的路径(attachments/<docId>/<filename>)，不是
    // 绝对路径——这样导出的 markdown 换台设备/换用户名都能打开，是知识库同步
    // (Phase 8c)的前提。NormalTextEdit::loadResource() 靠 setResourceBaseDir()
    // 拿到的根目录把这个相对路径拼回绝对路径再加载。
    //
    // 已知限制：这个改动之前贴的图，正文里存的还是绝对路径，这轮不做自动迁移
    // ——旧文档的图片链接换设备后依然是死链接，需要用户手动重新贴一次图。
    const QString relativePath = QStringLiteral("attachments/%1/%2").arg(m_currentId, fileName);
    QTextCursor cursor = m_normalEdit->textCursor();
    cursor.insertImage(image, relativePath);
    m_normalEdit->rescaleImages();
}

// ---- 状态展示 ----

void KbEditorView::markDirty()
{
    m_dirty = true;
    updateSaveState();
}

void KbEditorView::updateSaveState()
{
    m_saveStateLabel->setText(m_dirty ? tr("未保存") : tr("已保存"));
    refreshSyncState();
}

void KbEditorView::refreshSyncState()
{
    if (m_currentId.isEmpty()) {
        m_footerSyncLabel->clear();
        return;
    }
    // 以前这里是写死的"本地 · 待同步"(Phase 8b 占位，注释还留着"这轮 syncedAt
    // 恒为 0")，接上真实同步之后没人改——于是**任何文档、任何时候**右下角都
    // 显示待同步，用户以为同步坏了，实际上云端早就同步过了。现在按 store 里
    // 这篇的真实状态算：updatedAt > syncedAt 即"本地有服务端还没确认的改动"。
    for (const KbDocument &doc : m_store->listDocuments()) {
        if (doc.id != m_currentId)
            continue;
        const bool pending = doc.unsynced() || doc.serverId.isEmpty();
        m_footerSyncLabel->setText(pending ? tr("本地 · 待同步") : tr("已同步"));
        m_footerSyncLabel->setToolTip(
            pending ? tr("这篇文档还有改动没被服务端确认，同步完成后会变成已同步")
                    : tr("这篇文档的内容与服务端一致"));
        return;
    }
    m_footerSyncLabel->setText(tr("本地 · 待同步"));
}

void KbEditorView::updateFooter()
{
    if (m_currentId.isEmpty()) {
        m_footerLeftLabel->clear();
        return;
    }
    const QString sizeText = QStringLiteral("markdown · %1 KB").arg(QString::number(m_meta.sizeBytes / 1024.0, 'f', 1));
    QString posText;
    if (m_sourceMode) {
        const QTextCursor cursor = m_sourceEdit->textCursor();
        posText = tr("行 %1 列 %2").arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1);
    } else {
        const QTextCursor cursor = m_normalEdit->textCursor();
        posText = tr("行 %1 列 %2").arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1);
    }
    m_footerLeftLabel->setText(sizeText + QStringLiteral("    ") + posText + tr("    Ctrl+S 保存"));
}

void KbEditorView::rebuildTagsRow()
{
    qDeleteAll(m_tagsRow->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly));
    auto *layout = qobject_cast<QHBoxLayout *>(m_tagsRow->layout());
    for (const QString &tag : std::as_const(m_meta.tags)) {
        auto *chip = new QLabel(tag, m_tagsRow);
        chip->setProperty("tag", QStringLiteral("neutral"));
        chip->style()->unpolish(chip);
        chip->style()->polish(chip);
        layout->addWidget(chip);
    }
    // "+标签"要能点击，QLabel 没有 clicked 信号，换成 QPushButton 走 Ghost
    // 变体(项目里按钮统一走 theme::styleButton())，视觉上跟其它 chip 不完全
    // 一样，但比装事件过滤器简单可靠。
    auto *addChip = new QPushButton(tr("＋ 标签"), m_tagsRow);
    theme::styleButton(addChip, theme::ButtonVariant::Ghost);
    connect(addChip, &QPushButton::clicked, this, &KbEditorView::addTagPrompt);
    layout->addWidget(addChip);
    layout->addStretch(1);
}

void KbEditorView::addTagPrompt()
{
    bool ok = false;
    const QString tag = QInputDialog::getText(this, tr("添加标签"), tr("标签名："), QLineEdit::Normal,
                                                QString(), &ok);
    if (!ok || tag.trimmed().isEmpty())
        return;
    if (!m_meta.tags.contains(tag.trimmed()))
        m_meta.tags << tag.trimmed();
    rebuildTagsRow();
    markDirty();
}
