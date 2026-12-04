#include "app/tabbar.h"

#include <QHBoxLayout>
#include <QToolButton>

#include "app/tabitem.h"
#include "app/windowcontrolbutton.h"
#include "style/theme.h"

TabBar::TabBar(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(theme::kTopBarHeight);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    m_connectionItem = new TabItem(TabItem::Kind::Connection, this);
    m_connectionItem->setClosable(false);
    m_connectionItem->setActive(true); // 启动时默认停在连接 tab
    connect(m_connectionItem, &TabItem::activated, this,
            [this]() { setActiveTab(kConnectionTabId); });
    m_layout->addWidget(m_connectionItem);

    m_newTabButton = new QToolButton(this);
    m_newTabButton->setText(QStringLiteral("+"));
    m_newTabButton->setFixedSize(theme::kNewTabButtonWidth, theme::kTopBarHeight);
    m_newTabButton->setAutoRaise(true);
    m_newTabButton->setCursor(Qt::PointingHandCursor);
    theme::styleDynamic(m_newTabButton, [this]() {
        m_newTabButton->setStyleSheet(
            QStringLiteral("QToolButton { border: none; background: transparent; color: %1; font-size: 15px; } "
                           "QToolButton:hover { color: %2; }")
                .arg(theme::cssRgba(theme::textAlpha(60)), theme::accent700().name()));
    });
    connect(m_newTabButton, &QToolButton::clicked, this, &TabBar::newTabRequested);
    m_layout->addWidget(m_newTabButton);

    m_layout->addStretch(0); // 占位；真正撑开窗口拖拽区的 stretch 在 TopBar 里
}

TabBar::Entry *TabBar::findEntry(int tabId)
{
    for (Entry &e : m_sessions) {
        if (e.id == tabId)
            return &e;
    }
    return nullptr;
}

int TabBar::addSessionTab()
{
    const int id = m_nextTabId++;
    auto *item = new TabItem(TabItem::Kind::Session, this);
    item->setClosable(true);
    connect(item, &TabItem::activated, this, [this, id]() { setActiveTab(id); });
    connect(item, &TabItem::closeRequested, this, [this, id]() { emit tabCloseRequested(id); });
    connect(item, &TabItem::previewRequested, this, [this, id, item]() {
        emit tabPreviewRequested(id, item->mapToGlobal(QPoint(0, item->height())));
    });
    connect(item, &TabItem::previewHideRequested, this, &TabBar::tabPreviewHideRequested);

    m_sessions.append({id, item});
    // 插在"+"按钮之前，让新 tab 始终排在已有 tab 的最右边。
    m_layout->insertWidget(m_layout->indexOf(m_newTabButton), item);
    m_mru.append(id);
    return id;
}

void TabBar::removeSessionTab(int tabId)
{
    for (int i = 0; i < m_sessions.size(); ++i) {
        if (m_sessions[i].id == tabId) {
            m_sessions[i].item->deleteLater();
            m_sessions.removeAt(i);
            break;
        }
    }
    m_mru.removeAll(tabId);
    if (m_activeTab == tabId) {
        const int next = m_mru.isEmpty() ? kConnectionTabId : m_mru.first();
        setActiveTab(next);
    }
}

void TabBar::applyActiveVisuals()
{
    m_connectionItem->setActive(m_activeTab == kConnectionTabId);
    m_connectionItem->setCollapsed(m_activeTab != kConnectionTabId);
    for (Entry &e : m_sessions)
        e.item->setActive(e.id == m_activeTab);
}

void TabBar::touchMru(int tabId)
{
    m_mru.removeAll(tabId);
    m_mru.prepend(tabId);
}

void TabBar::setActiveTab(int tabId)
{
    // 目标 tab 已经不存在(比如刚被关闭、或者调用方传了个野 id)，退回连接 tab
    // 而不是静默什么都不做——保证 TabBar 的状态始终指向一个真实存在的 tab。
    if (tabId != kConnectionTabId && findEntry(tabId) == nullptr)
        tabId = kConnectionTabId;

    const bool changed = (tabId != m_activeTab);
    m_activeTab = tabId;
    applyActiveVisuals();
    touchMru(tabId);
    if (changed)
        emit activeTabChanged(tabId);
}

void TabBar::setTabProtocolCode(int tabId, const QString &code)
{
    if (Entry *e = findEntry(tabId))
        e->item->setProtocolCode(code);
}

void TabBar::setTabTitle(int tabId, const QString &title)
{
    if (Entry *e = findEntry(tabId))
        e->item->setTitleText(title);
}

void TabBar::setTabOsIcon(int tabId, const QString &osId)
{
    if (Entry *e = findEntry(tabId))
        e->item->setOsIcon(osId);
}

void TabBar::setTabConnected(int tabId, bool connected)
{
    if (Entry *e = findEntry(tabId))
        e->item->setConnected(connected);
}

void TabBar::setTabStatusText(int tabId, const QString &text)
{
    if (Entry *e = findEntry(tabId))
        e->item->setStatusText(text);
}

QList<int> TabBar::sessionTabIds() const
{
    QList<int> ids;
    ids.reserve(m_sessions.size());
    for (const Entry &e : m_sessions)
        ids << e.id;
    return ids;
}
