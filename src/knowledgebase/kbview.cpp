#include "knowledgebase/kbview.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QStackedWidget>

#include "core/syncclient.h"

#include "knowledgebase/kbcategorypanel.h"
#include "knowledgebase/kbdoclistpanel.h"
#include "knowledgebase/kbdocumentstore.h"
#include "knowledgebase/kbeditorview.h"
#include "knowledgebase/sharedkbview.h"

KbView::KbView(KbDocumentStore *store, TeamStore *teamStore, SyncClient *syncClient, QWidget *parent)
    : QWidget(parent), m_store(store), m_syncClient(syncClient)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_categoryPanel = new KbCategoryPanel(m_store, this);
    layout->addWidget(m_categoryPanel);

    // 右边两列有两种形态，用 QStackedWidget 换：本地文档(列表 + 编辑器)，和
    // 别人共享给我的文档(SharedKbView，数据来自服务端、不落本地)。做成两套
    // 而不是给现有列表加一个筛选项，是因为数据源完全不同——KbDocListPanel
    // 是 KbDocumentStore 的模型视图，塞一批不在 store 里的条目进去要么污染
    // 模型、要么处处特判。
    m_stack = new QStackedWidget(this);
    layout->addWidget(m_stack, 1);

    auto *localPage = new QWidget(m_stack);
    auto *localLayout = new QHBoxLayout(localPage);
    localLayout->setContentsMargins(0, 0, 0, 0);
    localLayout->setSpacing(0);

    m_docListPanel = new KbDocListPanel(m_store, localPage);
    localLayout->addWidget(m_docListPanel);

    m_editorView = new KbEditorView(m_store, teamStore, syncClient, localPage);
    localLayout->addWidget(m_editorView, 1);
    m_stack->addWidget(localPage);

    m_sharedView = new SharedKbView(m_syncClient, m_stack);
    m_stack->addWidget(m_sharedView);

    // 复制成功后立刻同步一次——复制发生在服务端，本地要 pull 回来才看得到
    // 那份副本；同步完成后刷新面板和列表，用户能立刻在"我的文档"里找到它。
    connect(m_sharedView, &SharedKbView::documentCopied, this, [this](const QString &) {
        if (m_syncClient)
            m_syncClient->syncNow();
    });
    if (m_syncClient) {
        connect(m_syncClient, &SyncClient::syncFinished, this, [this](bool ok, const QString &) {
            if (ok)
                refresh();
        });
    }

    connect(m_categoryPanel, &KbCategoryPanel::filterChanged, this, &KbView::handleFilterChanged);
    connect(m_categoryPanel, &KbCategoryPanel::filterChanged, m_docListPanel, &KbDocListPanel::setKbFilter);
    connect(m_categoryPanel, &KbCategoryPanel::searchTextChanged, m_docListPanel, &KbDocListPanel::setSearchText);
    connect(m_docListPanel, &KbDocListPanel::documentSelected, this, &KbView::handleDocumentSelected);
    connect(m_docListPanel, &KbDocListPanel::deleteDocumentRequested, this, &KbView::handleDeleteDocument);
    connect(m_editorView, &KbEditorView::deleteRequested, this, &KbView::handleDeleteDocument);
    connect(m_docListPanel, &KbDocListPanel::newDocumentRequested, this, [this]() {
        const QString id = m_store->createDocument();
        refresh();
        m_focusTitleOnNextOpen = true;
        // selectDocument() 触发 QListView 的 currentChanged -> documentSelected
        // -> handleDocumentSelected()，不用在这里再手动调一遍。
        m_docListPanel->selectDocument(id);
    });
    connect(m_editorView, &KbEditorView::documentSaved, this, [this](const QString &) { refresh(); });
    connect(m_editorView, &KbEditorView::privateMessageRequested, this, &KbView::privateMessageRequested);
    connect(m_sharedView, &SharedKbView::privateMessageRequested, this, &KbView::privateMessageRequested);
}

void KbView::handleFilterChanged(const KbFilter &filter)
{
    const bool isSharedWithMe = filter.kind == KbFilter::Kind::SharedWithMeTeam
        || filter.kind == KbFilter::Kind::SharedWithMePublic;
    if (!isSharedWithMe) {
        m_stack->setCurrentIndex(0);
        return;
    }
    m_sharedView->setScope(filter.kind == KbFilter::Kind::SharedWithMeTeam ? QStringLiteral("team")
                                                                           : QStringLiteral("public"));
    m_stack->setCurrentIndex(1);
    // 每次切进来都重新拉一次，不缓存：共享范围随时可能变(别人取消共享、自己
    // 退了团队)，拿旧结果给用户看会出现"点进去 404"这种更差的体验。
    m_sharedView->reload();
}

void KbView::refresh()
{
    m_categoryPanel->reload();
    m_docListPanel->reload();
    // 打开着的那篇也要跟着看一眼：远端改过就重载（没改过、或者本地有没保存的
    // 改动，它自己会跳过——见 KbEditorView::refreshFromStoreIfUnmodified()）。
    // 同步落地之后走的是这条路径（documentsChanged 与 syncFinished 都会调到
    // refresh()），所以另一台设备改完的正文不用重开这篇文档、更不用重启应用。
    m_editorView->refreshFromStoreIfUnmodified();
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

void KbView::handleDeleteDocument(const QString &id)
{
    if (id.isEmpty())
        return;

    QString title = tr("未命名文档");
    for (const KbDocument &doc : m_store->listDocuments()) {
        if (doc.id == id) {
            if (!doc.title.trimmed().isEmpty())
                title = doc.title;
            break;
        }
    }

    // 默认按钮是"否"：删除不可撤销，附件目录也会一起清掉。
    const auto reply = QMessageBox::question(
        this, tr("删除文档"),
        tr("确定要删除“%1”吗？\n\n正文和附件会一起删除，无法恢复。若这篇文档已经同步过，"
           "其他设备上的同一篇也会被删除。")
            .arg(title),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes)
        return;

    // 先清编辑器再删文件：编辑器里如果还开着这篇（甚至带着没保存的修改），
    // 删完再刷新时会再去读一个已经不存在文件。
    if (m_editorView->currentDocumentId() == id)
        m_editorView->clearDocument();

    if (!m_store->removeDocument(id))
        QMessageBox::warning(this, tr("删除失败"), tr("文件没能删干净，请检查磁盘权限。"));

    refresh();
    // 已同步过的文档删完会留下墓碑，主动同步一次让服务端和其他设备尽快跟上。
    if (m_syncClient != nullptr)
        m_syncClient->syncNow();
}

void KbView::handleDocumentSelected(const QString &id)
{
    m_editorView->openDocument(id, m_focusTitleOnNextOpen);
    m_focusTitleOnNextOpen = false;
}

void KbView::openDocument(const QString &id)
{
    m_categoryPanel->selectFilter(KbFilter{});
    m_categoryPanel->clearSearch();
    m_docListPanel->reload();
    m_docListPanel->selectDocument(id);
}

void KbView::createDocumentWithContent(const QString &title, const QString &markdown)
{
    const QString id = m_store->createDocument(title);
    m_store->saveBody(id, markdown);
    refresh();
    m_focusTitleOnNextOpen = true;
    m_docListPanel->selectDocument(id);
}
