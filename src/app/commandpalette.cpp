#include "app/commandpalette.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

#include <utility>

#include "core/profilestore.h"
#include "core/snippetstore.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/theme.h"

namespace
{
constexpr int kEntryIndexRole = Qt::UserRole + 1;

QString kindLabel(PaletteEntryKind kind)
{
    switch (kind) {
    case PaletteEntryKind::Action:
        return QCoreApplication::translate("CommandPalette", "动作");
    case PaletteEntryKind::Snippet:
        return QCoreApplication::translate("CommandPalette", "片段");
    case PaletteEntryKind::Connection:
        return QCoreApplication::translate("CommandPalette", "连接");
    case PaletteEntryKind::KnowledgeDocument:
        return QCoreApplication::translate("CommandPalette", "知识库");
    }
    return QString();
}
} // namespace

CommandPaletteDialog::CommandPaletteDialog(ProfileStore *store, KbDocumentStore *kbStore,
                                           SnippetStore *snippetStore, QVector<PaletteAction> actions,
                                           QWidget *parent)
    : FramelessDialog(parent), m_store(store), m_kbStore(kbStore), m_snippetStore(snippetStore),
      m_actions(std::move(actions))
{
    setWindowTitle(tr("命令面板"));
    setFixedWidth(560);
    setMinimumHeight(420);

    if (m_store != nullptr) {
        for (const ConnectionGroup &group : m_store->listGroups())
            m_groupNames.insert(group.id, group.name);
        m_profiles = m_store->listProfiles();
    }
    if (m_kbStore != nullptr)
        m_documents = m_kbStore->listDocuments();
    if (m_snippetStore != nullptr)
        m_snippets = m_snippetStore->snippets();

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace2());

    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("搜索连接 / 知识库 / 片段 / 动作…（group:xxx proto:ssh）"));
    m_search->setAccessibleName(tr("命令面板搜索"));
    m_search->setAccessibleDescription(tr("输入关键词，↑↓ 选择，Enter 执行，Esc 关闭"));
    // ↑/↓ 挪选中项、Enter 执行——都是在 QLineEdit 有焦点的情况下按的，装一个
    // 事件过滤器拦在它前面，而不是做成 QShortcut（QLineEdit 自己会先吃掉
    // 方向键用于光标移动，快捷键那一层根本收不到）。
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, [this]() { rebuild(); });
    layout->addWidget(m_search);

    m_list = new QListWidget(this);
    m_list->setAccessibleName(tr("命令面板结果"));
    // 选中行底是 accent 蓝（两套主题同一个值），文字用固定的浅色而不是
    // theme::bg()——深色模式下 bg() 会变深，对比度反而不够（跟原快速连接
    // 弹窗的处理一致）。
    theme::styleDynamic(m_list, [this]() {
        m_list->setStyleSheet(
            QStringLiteral("QListWidget { background: transparent; border: 1px solid %1; }"
                           "QListWidget::item { padding: 6px 10px; }"
                           "QListWidget::item:selected { background: %2; color: #f2f2f3; }")
                .arg(theme::cssRgba(theme::dividerColor()), theme::accent().name()));
    });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *) { acceptCurrent(); });
    layout->addWidget(m_list, 1);

    rebuild();
    m_search->setFocus();
}

bool CommandPaletteDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Down) {
            m_list->setCurrentRow(qMin(m_list->currentRow() + 1, m_list->count() - 1));
            return true;
        }
        if (keyEvent->key() == Qt::Key_Up) {
            m_list->setCurrentRow(qMax(m_list->currentRow() - 1, 0));
            return true;
        }
        if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            acceptCurrent();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void CommandPaletteDialog::rebuild()
{
    m_list->clear();
    m_entries.clear();
    if (m_store == nullptr)
        return;

    m_entries = buildPaletteEntries(m_search->text(), m_profiles, m_groupNames, m_documents, m_snippets,
                                    m_actions);
    for (int i = 0; i < m_entries.size(); ++i) {
        const PaletteEntry &entry = m_entries.at(i);
        const QString text = entry.subtitle.isEmpty()
                                 ? QStringLiteral("%1  %2").arg(kindLabel(entry.kind), entry.title)
                                 : QStringLiteral("%1  %2    %3")
                                       .arg(kindLabel(entry.kind), entry.title, entry.subtitle);
        auto *item = new QListWidgetItem(text, m_list);
        item->setData(kEntryIndexRole, i);
        if (!entry.subtitle.isEmpty())
            item->setToolTip(entry.subtitle);
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
}

void CommandPaletteDialog::acceptCurrent()
{
    QListWidgetItem *item = m_list->currentItem();
    if (item == nullptr)
        return;
    const int index = item->data(kEntryIndexRole).toInt();
    if (index < 0 || index >= m_entries.size())
        return;
    const PaletteEntry &entry = m_entries.at(index);
    switch (entry.kind) {
    case PaletteEntryKind::Action:
        m_selectedKind = ResultKind::Action;
        m_selectedActionId = entry.id;
        break;
    case PaletteEntryKind::Connection:
        m_selectedKind = ResultKind::Connection;
        m_selectedProfileId = entry.id.toLongLong();
        break;
    case PaletteEntryKind::Snippet:
        m_selectedKind = ResultKind::Snippet;
        m_selectedSnippetId = entry.id;
        break;
    case PaletteEntryKind::KnowledgeDocument:
        m_selectedKind = ResultKind::KnowledgeDocument;
        m_selectedDocumentId = entry.id;
        break;
    }
    accept();
}
