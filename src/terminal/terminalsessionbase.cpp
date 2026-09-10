#include "terminal/terminalsessionbase.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>

#include "app/shortcutregistry.h"
#include "style/theme.h"
#include "terminal/experimental/termwidget.h"

TerminalSessionBase::TerminalSessionBase(QWidget *parent) : SessionView(parent)
{
    buildUi();
}

void TerminalSessionBase::buildUi()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_term = new TermWidget(this);
    layout->addWidget(m_term);

    // 字体/配色/光标/回滚/选中即复制/粘贴确认/IME/选区/复制粘贴快捷键都由
    // TermWidget 自己读同一套 QSettings 处理，这里不再逐项转发——原来那一大段
    // setTerminalFont/setColorScheme/setHistorySize... 是 QTermWidget 时代
    // 必须的，因为那个控件不认识我们的设置键。
    connect(m_term, &TermWidget::titleChanged, this, &TerminalSessionBase::handleTitleChanged);
    connect(m_term, &TermWidget::finished, this, &TerminalSessionBase::notifySessionFinished);

    m_term->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_term, &QWidget::customContextMenuRequested, this, &TerminalSessionBase::showContextMenu);

    // 会话结束提示条。交互规格"连接生命周期"一节要求状态只在 tab 标记、状态栏、
    // 会话内提示三处表达，**不弹全局对话框**，所以这是贴在终端下方的一条窄条。
    // 默认隐藏，会话结束时才出现。
    m_endedBar = new QWidget(this);
    m_endedBar->setObjectName(QStringLiteral("SessionEndedBar"));
    auto *barLayout = new QHBoxLayout(m_endedBar);
    barLayout->setContentsMargins(theme::kSpace4(), theme::kSpace2(), theme::kSpace4(), theme::kSpace2());
    barLayout->setSpacing(theme::kSpace3());
    m_endedLabel = new QLabel(QStringLiteral("会话已结束"), m_endedBar);
    barLayout->addWidget(m_endedLabel);
    barLayout->addStretch(1);
    auto *reconnectButton = new QPushButton(QStringLiteral("重连"), m_endedBar);
    theme::styleButton(reconnectButton, theme::ButtonVariant::Primary);
    connect(reconnectButton, &QPushButton::clicked, this, &SessionView::reconnectRequested);
    barLayout->addWidget(reconnectButton);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), m_endedBar);
    theme::styleButton(closeButton, theme::ButtonVariant::Ghost);
    connect(closeButton, &QPushButton::clicked, this, &SessionView::closeRequested);
    barLayout->addWidget(closeButton);
    m_endedBar->hide();
    layout->addWidget(m_endedBar);

    setFocusProxy(m_term);
}

void TerminalSessionBase::configureAndStart(const LaunchParams &params)
{
    setTitleInternal(params.initialTitle);
    m_finishHandled = false;
    if (m_endedBar)
        m_endedBar->hide();
    if (!m_term->start(params.program)) {
        setState(ConnectionState::Failed);
        return;
    }
    // 本地终端没有独立于"进程起没起来"的握手过程，直接标记已连接。
    setState(ConnectionState::Connected);
}

void TerminalSessionBase::startExternalStream(const QString &initialTitle)
{
    setTitleInternal(initialTitle);
    m_finishHandled = false;
    if (m_endedBar)
        m_endedBar->hide();
    m_term->startExternal();
    // 状态由子类按传输层的真实进展来推（SSH 有握手、认证这些真实阶段），
    // 这里不替它标 Connected。
    setState(ConnectionState::Connecting);
}

void TerminalSessionBase::setState(ConnectionState state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(m_state);
}

void TerminalSessionBase::notifySessionFinished()
{
    // 可能被触发多次（比如传输层先报错、再报断开），只处理第一次。
    if (m_finishHandled)
        return;
    m_finishHandled = true;
    handleFinished();
}

void TerminalSessionBase::handleFinished()
{
    setState(ConnectionState::Closed);
    if (m_autoCloseTabOnFinish) {
        emit closeRequested();
        return;
    }
    // 不自动关 tab 的（SSH）：画面停在最后一屏，上面浮一条提示 + 重连入口。
    if (m_endedBar)
        m_endedBar->show();
}

void TerminalSessionBase::handleTitleChanged(const QString &title)
{
    if (!title.isEmpty())
        setTitleInternal(title);
}

void TerminalSessionBase::setTitleInternal(const QString &title)
{
    if (m_title == title)
        return;
    m_title = title;
    emit titleChanged(m_title);
}

void TerminalSessionBase::showContextMenu(const QPoint &pos)
{
    const bool hasSelection = m_term->hasSelection();

    // 快捷键提示从 ShortcutRegistry 现取（terminal.copy/terminal.paste，跟
    // TermWidget::keyPressEvent() 里实际判断的是同一个 id），用户在设置页改过
    // 键位这里会跟着变，不是写死的文案。
    auto &registry = ShortcutRegistry::instance();
    QMenu menu(m_term);
    QAction *copyAction =
        menu.addAction(QStringLiteral("复制\t%1").arg(registry.current(QStringLiteral("terminal.copy")).toString()));
    copyAction->setEnabled(hasSelection);
    connect(copyAction, &QAction::triggered, m_term, &TermWidget::copySelection);
    QAction *pasteAction =
        menu.addAction(QStringLiteral("粘贴\t%1").arg(registry.current(QStringLiteral("terminal.paste")).toString()));
    connect(pasteAction, &QAction::triggered, m_term, &TermWidget::pasteFromClipboard);

    menu.addSeparator();
    if (hasSelection) {
        // 新文档反正是刚建的，选中的文字直接写进正文，不用再让用户自己在编辑器
        // 里 Ctrl+V 一遍。sourceHost 直接用 tabTitle()——SSH 已经是 user@host
        // 这种形式，本地终端是 shell 标题，都不用另外去查 ConnectionProfile。
        // 顺手也复制一份到系统剪贴板，用户还想粘到别处用得上。
        const QString selectedText = m_term->selectedText();
        connect(menu.addAction(QStringLiteral("保存到知识库")), &QAction::triggered, this, [this, selectedText]() {
            m_term->copySelection();
            emit kbSaveNewRequested(m_title, selectedText);
        });
    }

    menu.exec(m_term->mapToGlobal(pos));
}
