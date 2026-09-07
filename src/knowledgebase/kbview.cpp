#include "knowledgebase/kbview.h"

#include <QDateTime>
#include <QHBoxLayout>

#include "knowledgebase/kbcategorypanel.h"
#include "knowledgebase/kbdoclistpanel.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/kbeditorview.h"

KbView::KbView(KbDocumentStore *store, TeamStore *teamStore, QWidget *parent) : QWidget(parent), m_store(store)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_categoryPanel = new KbCategoryPanel(m_store, this);
    layout->addWidget(m_categoryPanel);

    m_docListPanel = new KbDocListPanel(m_store, this);
    layout->addWidget(m_docListPanel);

    m_editorView = new KbEditorView(m_store, teamStore, this);
    layout->addWidget(m_editorView, 1);

    connect(m_categoryPanel, &KbCategoryPanel::filterChanged, m_docListPanel, &KbDocListPanel::setKbFilter);
    connect(m_categoryPanel, &KbCategoryPanel::searchTextChanged, m_docListPanel, &KbDocListPanel::setSearchText);
    connect(m_docListPanel, &KbDocListPanel::documentSelected, this, &KbView::handleDocumentSelected);
    connect(m_docListPanel, &KbDocListPanel::newDocumentRequested, this, [this]() {
        const QString id = m_store->createDocument();
        refresh();
        m_focusTitleOnNextOpen = true;
        // selectDocument() 触发 QListView 的 currentChanged -> documentSelected
        // -> handleDocumentSelected()，不用在这里再手动调一遍。
        m_docListPanel->selectDocument(id);
    });
    connect(m_editorView, &KbEditorView::documentSaved, this, [this](const QString &) { refresh(); });
}

void KbView::refresh()
{
    m_categoryPanel->reload();
    m_docListPanel->reload();
}

void KbView::createDocumentFromHost(const QString &sourceHost, const QString &content)
{
    const QString title =
        QStringLiteral("%1 %2").arg(sourceHost, QDateTime::currentDateTime().toString(QStringLiteral("MM-dd HH:mm")));
    const QString id = m_store->createDocument(title);
    // 多行内容套一层 ``` 围栏——终端选区本来就是日志/命令输出，字面文本里
    // 很可能含 #/-/> 这类 markdown 行首标记，不围起来直接当 markdown 源码
    // 加载会被误渲染成标题/列表/引用。单行也一并围上，判断逻辑保持一个
    // 分支，不用额外区分"单行要不要围"这种边界情况。
    const QString body = content.trimmed().isEmpty() ? content : QStringLiteral("```\n%1\n```").arg(content);
    m_store->saveBody(id, body);
    refresh();
    m_focusTitleOnNextOpen = true;
    // selectDocument() 触发 QListView 的 currentChanged -> documentSelected
    // -> handleDocumentSelected()；正文已经写盘过了，打开时就是"已保存"
    // 状态，不需要用户再手动保存一次。
    m_docListPanel->selectDocument(id);
}

void KbView::handleDocumentSelected(const QString &id)
{
    m_editorView->openDocument(id, m_focusTitleOnNextOpen);
    m_focusTitleOnNextOpen = false;
}
