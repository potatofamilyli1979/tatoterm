#include "knowledgebase/kbdoclistpanel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QListView>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include "knowledgebase/kbdocfilterproxymodel.h"
#include "knowledgebase/kbdocitemdelegate.h"
#include "knowledgebase/kbdoclistmodel.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/osicons.h"
#include "style/theme.h"

KbDocListPanel::KbDocListPanel(KbDocumentStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    setFixedWidth(theme::kDocListWidth);
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName(QStringLiteral("DocList"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *headerRow = new QWidget(this);
    headerRow->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(headerRow, [headerRow]() {
        headerRow->setStyleSheet(
            QStringLiteral("border-bottom: 1px solid %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *headerLayout = new QHBoxLayout(headerRow);
    headerLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    headerLayout->setSpacing(theme::kSpace2());
    auto *newButton = new QPushButton(tr("新建文档"), headerRow);
    theme::styleButton(newButton, theme::ButtonVariant::Primary);
    connect(newButton, &QPushButton::clicked, this, &KbDocListPanel::newDocumentRequested);
    headerLayout->addWidget(newButton, 1);
    auto *sortButton = new QToolButton(headerRow);
    sortButton->setText(QStringLiteral("▾"));
    sortButton->setPopupMode(QToolButton::InstantPopup);
    auto *sortMenu = new QMenu(sortButton);
    sortMenu->addAction(tr("按修改时间"), this, [this]() {
        m_proxy->setSortRole(KbDocListModel::ModifiedRole);
        m_proxy->sort(0, Qt::DescendingOrder);
        m_footerLabel->setText(tr("%1 篇 · 按修改时间").arg(m_proxy->rowCount()));
    });
    sortMenu->addAction(tr("按标题"), this, [this]() {
        m_proxy->setSortRole(Qt::DisplayRole);
        m_proxy->sort(0, Qt::AscendingOrder);
        m_footerLabel->setText(tr("%1 篇 · 按标题").arg(m_proxy->rowCount()));
    });
    sortButton->setMenu(sortMenu);
    headerLayout->addWidget(sortButton);
    layout->addWidget(headerRow);

    m_model = new KbDocListModel(this);
    m_proxy = new KbDocFilterProxyModel(m_store, this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setSortRole(KbDocListModel::ModifiedRole);
    m_proxy->sort(0, Qt::DescendingOrder);

    m_listView = new QListView(this);
    m_listView->setModel(m_proxy);
    m_listView->setItemDelegate(new KbDocItemDelegate(m_listView));
    m_listView->setMouseTracking(true);
    m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_listView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // 右键菜单：删除文档。删除本身带确认，这里只负责把"哪一篇"报上去。
    m_listView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_listView, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QModelIndex proxyIndex = m_listView->indexAt(pos);
        if (!proxyIndex.isValid())
            return;
        const QString id = m_proxy->mapToSource(proxyIndex).data(KbDocListModel::IdRole).toString();
        if (id.isEmpty())
            return;
        m_listView->setCurrentIndex(proxyIndex);
        QMenu menu(this);
        QAction *deleteAction = menu.addAction(
            osicons::tintedResource(QStringLiteral(":/icons/trash.svg"), theme::text(), 16), tr("删除文档"));
        if (menu.exec(m_listView->viewport()->mapToGlobal(pos)) == deleteAction)
            emit deleteDocumentRequested(id);
    });
    // Delete 键删除当前选中的文档（列表有焦点时）。
    m_listView->installEventFilter(this);

    connect(m_listView, &QListView::activated, this, [this](const QModelIndex &index) {
        emit documentSelected(index.data(KbDocListModel::IdRole).toString());
    });
    connect(m_listView->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &current, const QModelIndex &) {
                if (current.isValid())
                    emit documentSelected(current.data(KbDocListModel::IdRole).toString());
            });
    layout->addWidget(m_listView, 1);

    m_footerLabel = new QLabel(this);
    m_footerLabel->setFixedHeight(28);
    m_footerLabel->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    m_footerLabel->setFont(theme::monoFont(9));
    theme::styleDynamic(m_footerLabel, [this]() {
        m_footerLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    layout->addWidget(m_footerLabel);

    reload();
}

void KbDocListPanel::reload()
{
    m_model->setRows(m_store->listDocuments());
    updateFooter();
}

void KbDocListPanel::setKbFilter(const KbFilter &filter)
{
    m_proxy->setKbFilter(filter);
    updateFooter();
}

void KbDocListPanel::setSearchText(const QString &text)
{
    m_proxy->setFilterText(text);
    updateFooter();
}

void KbDocListPanel::selectDocument(const QString &id)
{
    const int sourceRow = m_model->indexOfId(id);
    if (sourceRow < 0)
        return;
    const QModelIndex proxyIndex = m_proxy->mapFromSource(m_model->index(sourceRow, 0));
    m_listView->setCurrentIndex(proxyIndex);
}

void KbDocListPanel::updateFooter()
{
    m_footerLabel->setText(tr("%1 篇 · 按修改时间").arg(m_proxy->rowCount()));
}


bool KbDocListPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_listView && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Delete) {
            const QModelIndex proxyIndex = m_listView->currentIndex();
            if (proxyIndex.isValid()) {
                const QString id = m_proxy->mapToSource(proxyIndex).data(KbDocListModel::IdRole).toString();
                if (!id.isEmpty()) {
                    emit deleteDocumentRequested(id);
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
