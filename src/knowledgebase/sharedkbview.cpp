#include "knowledgebase/sharedkbview.h"

#include <QAction>
#include <QHBoxLayout>
#include <QMenu>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSplitter>
#include <QPushButton>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include "core/syncclient.h"
#include "knowledgebase/kbdiscussionpanel.h"
#include "style/theme.h"

namespace {
// 列表项里存文档 id，跟显示文本分开。
constexpr int kIdRole = Qt::UserRole + 1;
} // namespace

SharedKbView::SharedKbView(SyncClient *syncClient, QWidget *parent) : QWidget(parent), m_syncClient(syncClient)
{
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ── 左：搜索 + 列表 + 翻页 ──
    auto *listSide = new QWidget(this);
    listSide->setObjectName(QStringLiteral("KbDocListPanel")); // 复用文档列表那一列的 QSS
    listSide->setFixedWidth(280);
    auto *listLayout = new QVBoxLayout(listSide);
    listLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    listLayout->setSpacing(theme::kSpace2());

    m_searchEdit = new QLineEdit(listSide);
    m_searchEdit->setPlaceholderText(tr("搜索共享文档"));
    m_searchEdit->setClearButtonEnabled(true);
    listLayout->addWidget(m_searchEdit);

    m_list = new QListWidget(listSide);
    m_list->setFrameShape(QFrame::NoFrame);
    listLayout->addWidget(m_list, 1);

    auto *pager = new QHBoxLayout();
    pager->setSpacing(theme::kSpace2());
    m_prevButton = new QPushButton(tr("上一页"), listSide);
    m_nextButton = new QPushButton(tr("下一页"), listSide);
    theme::styleButton(m_prevButton, theme::ButtonVariant::Ghost);
    theme::styleButton(m_nextButton, theme::ButtonVariant::Ghost);
    pager->addWidget(m_prevButton);
    pager->addStretch(1);
    pager->addWidget(m_nextButton);
    listLayout->addLayout(pager);

    root->addWidget(listSide);

    // ── 右：正文 ──
    auto *detailSide = new QWidget(this);
    auto *detailLayout = new QVBoxLayout(detailSide);
    detailLayout->setContentsMargins(theme::kSpace6(), theme::kSpace4(), theme::kSpace6(), theme::kSpace4());
    detailLayout->setSpacing(theme::kSpace3());

    auto *headRow = new QHBoxLayout();
    m_meta = new QLabel(detailSide);
    m_meta->setWordWrap(true);
    headRow->addWidget(m_meta, 1);
    m_copyButton = new QPushButton(tr("保存到个人知识库"), detailSide);
    theme::styleButton(m_copyButton, theme::ButtonVariant::Primary);
    m_copyButton->setEnabled(false);
    headRow->addWidget(m_copyButton);
    detailLayout->addLayout(headRow);

    m_body = new QTextBrowser(detailSide);
    // 正文走"设置 · 外观 · 文档字体"——跟知识库编辑器两个模式共用 QSS 里那一条
    // font-family 声明(#EditorSource, #EditorPreview, #KbSharedBody，见
    // assets/qss/tatoterm-light.qss)。不给 objectName 的话它会顺着裸 QWidget 规则
    // 用界面字体，同一个文档在"自己编辑"和"别人共享给我"两处长得不一样。
    m_body->setObjectName(QStringLiteral("KbSharedBody"));
    // 只读，但要能选中复制；外链交给系统浏览器，不在这个控件里导航。
    m_body->setOpenExternalLinks(true);
    m_body->setFrameShape(QFrame::NoFrame);

    m_detailSplitter = new QSplitter(Qt::Vertical, detailSide);
    m_detailSplitter->setChildrenCollapsible(false);
    m_detailSplitter->addWidget(m_body);
    m_discussionPanel = new KbDiscussionPanel(m_syncClient, m_detailSplitter);
    m_discussionPanel->setVisible(false);
    m_detailSplitter->addWidget(m_discussionPanel);
    m_detailSplitter->setStretchFactor(0, 1);
    m_detailSplitter->setStretchFactor(1, 0);
    detailLayout->addWidget(m_detailSplitter, 1);
    connect(m_discussionPanel, &KbDiscussionPanel::privateMessageRequested, this,
            &SharedKbView::privateMessageRequested);

    auto *discussionRow = new QHBoxLayout();
    m_discussionButton = new QPushButton(tr("讨论"), detailSide);
    theme::styleButton(m_discussionButton, theme::ButtonVariant::Ghost);
    m_discussionButton->setEnabled(false);
    connect(m_discussionButton, &QPushButton::clicked, this, [this]() {
        const bool show = !m_discussionPanel->isVisible();
        m_discussionPanel->setVisible(show);
        m_discussionButton->setText(show ? tr("收起讨论") : tr("讨论"));
        if (show) {
            const int total = m_detailSplitter->height();
            const int bottom = qMin(260, qMax(120, total / 2));
            m_detailSplitter->setSizes({qMax(80, total - bottom), bottom});
            m_discussionPanel->refresh();
        }
    });
    discussionRow->addWidget(m_discussionButton);
    discussionRow->addStretch(1);
    detailLayout->addLayout(discussionRow);

    m_status = new QLabel(detailSide);
    m_status->setWordWrap(true);
    detailLayout->addWidget(m_status);

    root->addWidget(detailSide, 1);

    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(350);
    connect(m_searchDebounce, &QTimer::timeout, this, [this]() {
        m_page = 1; // 换了搜索词就回到第一页，否则会停在一个对新结果没意义的页码上
        fetchList();
    });
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { m_searchDebounce->start(); });

    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current, QListWidgetItem *) {
        if (current == nullptr)
            return;
        showDetail(current->data(kIdRole).toString());
    });
    connect(m_prevButton, &QPushButton::clicked, this, [this]() {
        if (m_page > 1) {
            --m_page;
            fetchList();
        }
    });
    connect(m_nextButton, &QPushButton::clicked, this, [this]() {
        ++m_page;
        fetchList();
    });
    connect(m_copyButton, &QPushButton::clicked, this, &SharedKbView::copyCurrent);

    // 列表右键菜单。共享文档一律只读，"保存到个人知识库"是唯一的写入动作，
    // 所以菜单里就这一项——右键点哪一条就对哪一条操作（先把它选中，让右边
    // 的正文跟着切过去，用户点完能立刻确认自己操作的是哪一篇）。
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_list->itemAt(pos);
        if (item == nullptr)
            return;
        m_list->setCurrentItem(item); // 顺带触发 showDetail()
        QMenu menu(this);
        connect(menu.addAction(tr("保存到个人知识库")), &QAction::triggered, this,
                &SharedKbView::copyCurrent);
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });

    // 正文区也给一份——用户看完一篇文章想保存时，手就在右边，不用再回到左边
    // 列表上去右键。QTextBrowser 自带的右键菜单有"复制/全选"，用 addAction()
    // 挂上去而不是整个接管，那两项本身是有用的。
    m_body->setContextMenuPolicy(Qt::ActionsContextMenu);
    auto *copyAction = new QAction(tr("保存到个人知识库"), m_body);
    connect(copyAction, &QAction::triggered, this, &SharedKbView::copyCurrent);
    m_body->addAction(copyAction);
}

void SharedKbView::setScope(const QString &scope)
{
    if (m_scope == scope)
        return;
    m_scope = scope;
    m_page = 1;
}

void SharedKbView::reload()
{
    m_page = 1;
    fetchList();
}

void SharedKbView::setStatus(const QString &text, bool isError)
{
    m_status->setText(text);
    // 出错用强调色，普通提示用弱化的正文色——跟 AccountSyncPanel 里状态文字
    // 的写法一致(theme::accent700() / theme::textAlpha())，不新造语义色。
    m_status->setStyleSheet(text.isEmpty()
                                ? QString()
                                : QStringLiteral("color: %1;")
                                      .arg(isError ? theme::accent700().name()
                                                   : theme::cssRgba(theme::textAlpha(65))));
}

void SharedKbView::fetchList()
{
    setStatus(tr("正在加载…"));
    m_list->clear();
    m_documents = {};
    m_currentId.clear();
    if (m_discussionPanel != nullptr) {
        m_discussionPanel->setDocumentId(QString());
        m_discussionPanel->setVisible(false);
    }
    if (m_discussionButton != nullptr) {
        m_discussionButton->setText(tr("讨论"));
        m_discussionButton->setEnabled(false);
    }

    const QString query = m_searchEdit->text().trimmed();
    m_syncClient->fetchSharedDocuments(
        m_scope, query, m_page, [this](bool ok, const QJsonObject &payload, const QString &error) {
            if (!ok) {
                setStatus(error, true);
                m_prevButton->setEnabled(false);
                m_nextButton->setEnabled(false);
                return;
            }
            m_documents = payload.value(QStringLiteral("documents")).toArray();
            for (const QJsonValue &value : m_documents) {
                const QJsonObject doc = value.toObject();
                const QString title = doc.value(QStringLiteral("title")).toString();
                auto *item = new QListWidgetItem(title.isEmpty() ? tr("未命名文档") : title, m_list);
                item->setData(kIdRole, doc.value(QStringLiteral("id")).toString());
                // 第二行给作者和范围，用 tooltip 而不是自定义 delegate——这一列
                // 的信息密度需求比本地文档列表低得多，不值得再写一个 delegate。
                const QString owner = doc.value(QStringLiteral("owner")).toObject()
                                          .value(QStringLiteral("name")).toString();
                const bool isTeam = doc.value(QStringLiteral("share_scope")).toString() == QStringLiteral("team");
                const QString teamName = doc.value(QStringLiteral("team")).toObject()
                                             .value(QStringLiteral("name")).toString();
                item->setToolTip(isTeam ? tr("%1 · 团队共享（%2）").arg(owner, teamName)
                                        : tr("%1 · 公开共享").arg(owner));
            }

            const int total = payload.value(QStringLiteral("total")).toInt();
            const bool hasNext = payload.value(QStringLiteral("has_next")).toBool();
            m_prevButton->setEnabled(m_page > 1);
            m_nextButton->setEnabled(hasNext);
            if (total == 0) {
                setStatus(m_searchEdit->text().trimmed().isEmpty()
                              ? tr("还没有人向你共享文档。")
                              : tr("没有匹配的文档。"));
                m_meta->clear();
                m_body->clear();
                m_copyButton->setEnabled(false);
            } else {
                setStatus(tr("第 %1 页 · 共 %2 篇").arg(m_page).arg(total));
                m_list->setCurrentRow(0); // 顺带触发 showDetail()
            }
        });
}

void SharedKbView::showDetail(const QString &id)
{
    m_currentId = id;
    m_copyButton->setEnabled(false);
    m_body->setPlainText(tr("正在加载…"));
    if (m_discussionPanel != nullptr) {
        m_discussionPanel->setDocumentId(QString());
        m_discussionPanel->setVisible(false);
    }
    if (m_discussionButton != nullptr) {
        m_discussionButton->setText(tr("讨论"));
        m_discussionButton->setEnabled(false);
    }

    m_syncClient->fetchSharedDocument(id, [this, id](bool ok, const QJsonObject &doc, const QString &error) {
        if (m_currentId != id)
            return; // 用户在这次请求返回之前已经点了别的文档，丢弃这份结果
        if (!ok) {
            m_body->setPlainText(QString());
            setStatus(error, true);
            return;
        }
        const QString owner = doc.value(QStringLiteral("owner")).toObject().value(QStringLiteral("name")).toString();
        const bool isTeam = doc.value(QStringLiteral("share_scope")).toString() == QStringLiteral("team");
        const QString teamName = doc.value(QStringLiteral("team")).toObject().value(QStringLiteral("name")).toString();
        m_meta->setText(QStringLiteral("%1 · %2")
                            .arg(owner, isTeam ? tr("团队共享（%1）").arg(teamName)
                                               : tr("公开共享")));
        // setMarkdown() 渲染成富文本——跟本地编辑器的"普通模式"是同一条路径
        // (KbEditorView 也是 QTextEdit::setMarkdown)，观感一致。QTextBrowser
        // 不执行脚本，也不会去加载远程资源，这里不需要额外做净化。
        m_body->setMarkdown(doc.value(QStringLiteral("body")).toString());
        m_copyButton->setEnabled(true);
        if (m_discussionPanel != nullptr)
            m_discussionPanel->setDocumentId(id);
        if (m_discussionButton != nullptr)
            m_discussionButton->setEnabled(true);
    });
}

void SharedKbView::copyCurrent()
{
    if (m_currentId.isEmpty())
        return;
    m_copyButton->setEnabled(false);
    setStatus(tr("正在保存…"));
    m_syncClient->copySharedDocument(m_currentId, [this](bool ok, const QJsonObject &payload, const QString &error) {
        m_copyButton->setEnabled(true);
        if (!ok) {
            setStatus(error, true);
            return;
        }
        const QString title = payload.value(QStringLiteral("title")).toString();
        setStatus(tr("已保存到个人知识库：%1").arg(title.isEmpty() ? tr("未命名文档") : title));
        // 复制发生在服务端，本地要同步一次才看得到那份副本。
        emit documentCopied(title);
    });
}
