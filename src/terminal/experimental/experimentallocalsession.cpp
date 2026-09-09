#include "terminal/experimental/experimentallocalsession.h"
#include "terminal/experimental/termwidget.h"

#include "app/shortcutregistry.h"

#include <QMenu>
#include <QVBoxLayout>

ExperimentalLocalSession::ExperimentalLocalSession(QWidget *parent) : SessionView(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_term = new TermWidget(this);
    layout->addWidget(m_term);
    setFocusProxy(m_term);

    connect(m_term, &TermWidget::finished, this, [this]() {
        m_state = ConnectionState::Closed;
        emit stateChanged(m_state);
        emit closeRequested();
    });
    connect(m_term, &TermWidget::titleChanged, this, &ExperimentalLocalSession::setTitleInternal);

    // 接管右键菜单，镜像 TerminalSessionBase::showContextMenu()——见
    // terminalsessionbase.cpp 里那份实现的注释。
    m_term->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_term, &QWidget::customContextMenuRequested, this, &ExperimentalLocalSession::showContextMenu);

    // TerminalSessionBase::configureAndStart() 里也是这个套路(见那边的
    // 注释)：本地终端没有真正意义上独立于"进程起没起来"的握手过程，直接
    // 标记 Connected。跟那边不一样的是这里不需要延迟一次重放去补
    // touchLastConnected()——这个实验性会话根本不关联任何 ConnectionProfile，
    // 不走"最近使用"统计那一套。
    if (m_term->start(QStringLiteral("/bin/bash"))) {
        m_state = ConnectionState::Connected;
    } else {
        m_state = ConnectionState::Failed;
    }
}

void ExperimentalLocalSession::focusInEvent(QFocusEvent *event)
{
    SessionView::focusInEvent(event);
    if (m_term)
        m_term->setFocus();
}

void ExperimentalLocalSession::setTitleInternal(const QString &title)
{
    if (title.isEmpty() || m_title == title)
        return;
    m_title = title;
    emit titleChanged(m_title);
}

void ExperimentalLocalSession::showContextMenu(const QPoint &pos)
{
    const bool hasSelection = m_term->hasSelection();

    // 快捷键提示——跟 TerminalSessionBase::showContextMenu() 一样从
    // ShortcutRegistry 现取(terminal.copy/terminal.paste，跟 TermWidget::
    // keyPressEvent() 里实际判断的是同一个 id)，用户在设置页改过键位这里
    // 会跟着变，不是写死的文案。之前漏加了这一段，实测跟真实终端的右键
    // 菜单一比对，那边有快捷键提示、这边没有。
    auto &registry = ShortcutRegistry::instance();
    QMenu menu(m_term);
    QAction *copyAction =
        menu.addAction(QStringLiteral("复制\t%1").arg(registry.current(QStringLiteral("terminal.copy")).toString()));
    copyAction->setEnabled(hasSelection);
    connect(copyAction, &QAction::triggered, m_term, &TermWidget::copySelection);
    QAction *pasteAction = menu.addAction(
        QStringLiteral("粘贴\t%1").arg(registry.current(QStringLiteral("terminal.paste")).toString()));
    connect(pasteAction, &QAction::triggered, m_term, &TermWidget::pasteFromClipboard);

    menu.addSeparator();
    if (hasSelection) {
        // 跟 TerminalSessionBase::showContextMenu() 一样：选中的文字直接写进
        // 新文档正文，顺手也复制一份到系统剪贴板。
        const QString selectedText = m_term->selectedText();
        connect(menu.addAction(QStringLiteral("保存到知识库")), &QAction::triggered, this, [this, selectedText]() {
            m_term->copySelection();
            emit kbSaveNewRequested(m_title, selectedText);
        });
    }

    menu.exec(m_term->mapToGlobal(pos));
}
