#include "connectionmanager/quickconnectdialog.h"

#include <QHash>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

#include "connectionmanager/searchquery.h"
#include "core/profilestore.h"
#include "style/theme.h"

namespace
{
constexpr int kProfileIdRole = Qt::UserRole + 1;
} // namespace

QuickConnectDialog::QuickConnectDialog(ProfileStore *store, QWidget *parent) : FramelessDialog(parent), m_store(store)
{
    setWindowTitle(QStringLiteral("快速连接"));
    setFixedWidth(480);
    setMinimumHeight(360);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace2());

    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(QStringLiteral("名称 / 地址 / group:xxx proto:ssh…"));
    // ↑/↓ 挪选中项、Enter 连接——都是在 QLineEdit 有焦点的情况下按的，
    // 装一个事件过滤器拦在它前面处理，而不是把这几个键单独做成 QShortcut
    // (QLineEdit 自己会先吃掉方向键用于光标移动，快捷键那一层根本收不到)。
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, &QuickConnectDialog::applyFilter);
    layout->addWidget(m_search);

    m_list = new QListWidget(this);
    // 选中项文字颜色是固定的浅色(不是 theme::bg())——选中行底是 accent
    // 蓝(两套主题同一个值)，需要的是"跟这个蓝色形成对比的浅色文字"这个
    // 语义，不是"当前主题背景色"，深色模式下 theme::bg() 会变成深色，
    // 用在这里反而对比度不够。跟 QSS 里 selection-color 处理输入框选区
    // 文字颜色是同一个道理，那边也是写死的浅色。
    theme::styleDynamic(m_list, [this]() {
        m_list->setStyleSheet(
            QStringLiteral("QListWidget { background: transparent; border: 1px solid %1; }"
                           "QListWidget::item { padding: 6px 10px; }"
                           "QListWidget::item:selected { background: %2; color: #f2f2f3; }")
                .arg(theme::cssRgba(theme::dividerColor()), theme::accent().name()));
    });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *) { acceptCurrent(); });
    layout->addWidget(m_list, 1);

    applyFilter(QString());
    m_search->setFocus();
}

bool QuickConnectDialog::eventFilter(QObject *watched, QEvent *event)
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

void QuickConnectDialog::applyFilter(const QString &text)
{
    m_list->clear();
    if (m_store == nullptr)
        return;

    const SearchQuery query = parseSearchQuery(text);
    QHash<qint64, QString> groupNames;
    for (const ConnectionGroup &g : m_store->listGroups())
        groupNames.insert(g.id, g.name);

    for (const ConnectionProfile &p : m_store->listProfiles()) {
        if (!searchQueryMatches(query, p, groupNames.value(p.groupId)))
            continue;
        auto *item = new QListWidgetItem(
            QStringLiteral("%1    %2").arg(connectionProtocolCode(p.protocol).toUpper(), p.name), m_list);
        item->setData(kProfileIdRole, p.id);
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
}

void QuickConnectDialog::acceptCurrent()
{
    QListWidgetItem *item = m_list->currentItem();
    if (item == nullptr)
        return;
    m_selectedProfileId = item->data(kProfileIdRole).toLongLong();
    accept();
}
