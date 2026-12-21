#include "terminal/terminalsessionbase.h"

#include "core/recordingstore.h"
#include "core/terminalprompt.h"

#include <QAction>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QDesktopServices>
#include <QEvent>
#include <QGuiApplication>
#include <QUrl>
#include <QKeyEvent>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QSettings>
#include <QStyle>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QLabel>
#include <QTimer>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "ai/aipanel.h"
#include "app/snippetprompt.h"
#include "app/trayicon.h"
#include "app/shortcutregistry.h"
#include "core/snippetstore.h"
#include "style/theme.h"
#include "terminal/experimental/termwidget.h"

TerminalSessionBase::TerminalSessionBase(CredentialStore *credentials, QWidget *parent)
    : SessionView(parent), m_credentials(credentials)
{
    m_promptTimer = new QTimer(this);
    m_promptTimer->setInterval(1200);
    connect(m_promptTimer, &QTimer::timeout, this, &TerminalSessionBase::checkInteractivePrompt);
    buildUi();
    buildFindBar();

    // 终端里的可点击链接：URL 打开浏览器，文件/主机地址先复制。
    connect(m_term, &TermWidget::linkActivated, this, [](const QString &target, int kind) {
        if (kind == 0)
            QDesktopServices::openUrl(QUrl(target));
        else
            QGuiApplication::clipboard()->setText(target);
    });

    // AI 面板：只有拿到 CredentialStore（能读 API key）的会话才有。远程协助
    // 的查看端传 nullptr，不挂这一页。
    if (m_credentials != nullptr) {
        m_aiPanel = new AiPanel(m_credentials, this);
        m_aiPanel->setContextProvider([this]() { return assistantContext(); });
        connect(m_aiPanel, &AiPanel::insertCommandRequested, this, &TerminalSessionBase::insertAssistantCommand);
        connect(m_aiPanel, &AiPanel::settingsRequested, this, &SessionView::assistantSettingsRequested);
        insertSidePanelTab(0, m_aiPanel, tr("AI 助手"));
    }
}

// 析构途中还会收到一次"终端进程退出"：~TermWidget() 里 kill() 掉 shell，
// QProcess::finished 是同步发出来的，于是 notifySessionFinished() ->
// setState() -> stateChanged -> SessionWindow 里刷新 tab/状态栏的那个 lambda
// 全都在这时候跑。而此刻这个会话的派生部分已经析构完、窗口往往也正在销毁，
// 实测必然段错误(关闭还开着本地终端的窗口，退出码 139)。
//
// m_finishHandled 本来就是"结束只处理一次"的标记，这里提前置上，把那次迟到的
// 信号挡在源头——比在 SessionWindow 那边逐处判断对象是否还活着可靠。
TerminalSessionBase::~TerminalSessionBase()
{
    m_finishHandled = true;
    // 会话被关掉时把录像收尾（写 meta/结束标记），不弹提示。
    m_recorder.stop();
}

void TerminalSessionBase::buildUi()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // 终端**不要贴着卡片边缘**。终端自己的底是深色的(#1d2d3d)，紧贴卡片那条
    // 1px 发线边框时，一是跟窗口外的投影连成一片、看不出边界（用户反馈"终端
    // 两侧没有阴影"），二是深色块直接顶到边框上显得脏。
    //
    // 左右各让出 **1px 分隔线**，直接贴着终端：上下两侧本来就是这样收住的
    // （tab 条的下边框、状态栏的上边框，见 QSS 的 #TitleBar border-bottom /
    // #StatusBar border-top），两侧补上同色的一条，终端才像一个被框住的面板。
    //
    // 为什么不留底色：先试过"2px 底色"，看着像终端装在一个相框里，还白丢列宽
    // ——终端是靠边到边体现可用宽度的；也试过"1px 底色 + 1px 线"，那两像素
    // 都是浅色、连成一条 2px 的浅带，反而看不出是条线。
    constexpr int kTerminalEdgeLine = 1;
    auto *content = new QWidget(this);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    // 1px 竖线。颜色跟 QSS 里 #TitleBar 的下边框 / #StatusBar 的上边框一致
    // （theme::dividerColor()），深浅色主题切换时由 styleDynamic 自动重刷。
    const auto makeEdgeLine = [this]() {
        auto *line = new QWidget(this);
        line->setFixedWidth(kTerminalEdgeLine);
        line->setAttribute(Qt::WA_StyledBackground, true);
        theme::styleDynamic(line, [line]() {
            line->setStyleSheet(
                QStringLiteral("background: %1;").arg(theme::cssRgba(theme::dividerColor())));
        });
        return line;
    };

    // 终端和侧面板放在一个 splitter 里——设计稿要求文件面板可拖宽。没有面板
    // 时 splitter 里只有终端，行为跟直接放终端一样。
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false); // 拖到 0 宽会让面板"消失但还占着"，用开关控制显隐更清楚
    // 用户拖过之后记住宽度（切走再切回来、下次开会话都保持）。只在面板真的
    // 显示着的时候记——隐藏时 splitter 里那一半是 0 宽，记下来就把设置毁了。
    connect(m_splitter, &QSplitter::splitterMoved, this, [this]() {
        if (m_sidePanel == nullptr || !m_sidePanel->isVisible())
            return;
        m_sidePanelWidth = qBound(260, m_sidePanel->width(), 560);
        QSettings().setValue(QStringLiteral("ssh/filePanelWidth"), m_sidePanelWidth);
    });
    m_term = new TermWidget(m_splitter);
    m_splitter->addWidget(m_term);

    auto *terminalRow = new QHBoxLayout();
    terminalRow->setContentsMargins(0, 0, 0, 0);
    terminalRow->setSpacing(0);
    terminalRow->addWidget(makeEdgeLine());
    terminalRow->addWidget(m_splitter, 1);
    terminalRow->addWidget(makeEdgeLine());
    contentLayout->addLayout(terminalRow, 1);

    // 字体/配色/光标/回滚/选中即复制/粘贴确认/IME/选区/复制粘贴快捷键都由
    // TermWidget 自己读同一套 QSettings 处理，这里不再逐项转发——原来那一大段
    // setTerminalFont/setColorScheme/setHistorySize... 是 QTermWidget 时代
    // 必须的，因为那个控件不认识我们的设置键。
    connect(m_term, &TermWidget::incomingData, this, [this](const QByteArray &data) {
        m_recorder.record(data);
        // 终端字节流里没有"进程正在等输入"的事件；保留最近输出，等 1.2 秒
        // 没有新输出时用 terminalprompt 的启发式判断是否停在确认/密码提示。
        m_recentOutput += QString::fromUtf8(data);
        if (m_recentOutput.size() > 4096)
            m_recentOutput = m_recentOutput.right(4096);
        m_promptNotified.clear();
        if (m_promptTimer != nullptr)
            m_promptTimer->start();
    });
    connect(m_term, &TermWidget::outgoingData, this, [this](const QByteArray &data) {
        Q_UNUSED(data);
        // 用户已经开始输入，当前提示不再"等待"，等新的输出/提示再判断。
        if (m_promptTimer != nullptr)
            m_promptTimer->stop();
        m_promptNotified.clear();
        m_recentOutput.clear();
    });
    connect(m_term, &TermWidget::titleChanged, this, &TerminalSessionBase::handleTitleChanged);
    // shell 集成（OSC 133）：命令结束的退出码原样上报，状态栏据此决定要不要
    // 显示"命令失败 · 问 AI"。没有注入脚本的 shell 不会发，界面就永远不会出现。
    connect(m_term, &TermWidget::shellCommandFinished, this, [this](int exitCode) {
        m_lastExitCode = exitCode;
        const bool wasRunning = m_commandRunning;
        m_commandRunning = false;
        if (wasRunning)
            notifyCommandFinished(exitCode, m_commandTimer.elapsed());
        emit shellCommandFinished(exitCode);
    });
    connect(m_term, &TermWidget::commandSubmitted, this, [this]() {
        m_commandTimer.restart();
        m_commandRunning = true;
    });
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
    m_endedLabel = new QLabel(tr("会话已结束"), m_endedBar);
    barLayout->addWidget(m_endedLabel);
    barLayout->addStretch(1);
    m_reconnectButton = new QPushButton(tr("重连"), m_endedBar);
    theme::styleButton(m_reconnectButton, theme::ButtonVariant::Primary);
    connect(m_reconnectButton, &QPushButton::clicked, this, &SessionView::reconnectRequested);
    barLayout->addWidget(m_reconnectButton);
    auto *closeButton = new QPushButton(tr("关闭"), m_endedBar);
    theme::styleButton(closeButton, theme::ButtonVariant::Ghost);
    connect(closeButton, &QPushButton::clicked, this, &SessionView::closeRequested);
    barLayout->addWidget(closeButton);
    m_endedBar->hide();
    contentLayout->addWidget(m_endedBar);

    layout->addWidget(content, 1);

    setFocusProxy(m_term);
}

void TerminalSessionBase::setSidePanel(QWidget *panel)
{
    if (m_sidePanel != nullptr) {
        m_sidePanel->setParent(nullptr);
        m_sidePanel->deleteLater();
        m_sidePanel = nullptr;
    }
    m_sidePanel = panel;
    if (panel == nullptr)
        return;
    // 设计稿 9a "02 分栏"：默认 340 宽，可拖 260–560。终端那半吃掉剩下的空间
    // ——远程运维时终端行数比什么都值钱，面板不该在窗口变大时跟着变宽。
    panel->setMinimumWidth(260);
    panel->setMaximumWidth(560);
    panel->hide();
    QSettings settings;
    m_sidePanelWidth = qBound(260, settings.value(QStringLiteral("ssh/filePanelWidth"), 340).toInt(), 560);
    setSidePanelOnLeft(settings.value(QStringLiteral("ssh/filePanelSide")).toString()
                       == QStringLiteral("left"));
}

void TerminalSessionBase::setSidePanelOnLeft(bool onLeft)
{
    m_sidePanelOnLeft = onLeft;
    QSettings().setValue(QStringLiteral("ssh/filePanelSide"),
                         onLeft ? QStringLiteral("left") : QStringLiteral("right"));
    if (m_sidePanel == nullptr)
        return;
    // QSplitter 没有"把某个 widget 挪到另一头"的 API，insertWidget() 到目标
    // 位置就是移动（同一个 widget 再 insert 一次会被摘下来重插，不会出现两份）。
    m_splitter->insertWidget(onLeft ? 0 : 1, m_sidePanel);
    // 终端那一半吃掉多余空间——远程运维时终端行列数比什么都值钱，窗口变大
    // 不该让文件面板跟着变宽。
    const int termIndex = onLeft ? 1 : 0;
    m_splitter->setStretchFactor(termIndex, 1);
    m_splitter->setStretchFactor(onLeft ? 0 : 1, 0);
    // qss 里 #SftpPanel[side="right"] 靠这个动态属性把分隔线换到另一边；
    // 改属性之后必须重算样式，Qt 不会自己重新匹配选择器。
    m_sidePanel->setProperty("side", onLeft ? "left" : "right");
    m_sidePanel->style()->unpolish(m_sidePanel);
    m_sidePanel->style()->polish(m_sidePanel);
    applySplitterSizes();
}

void TerminalSessionBase::ensureSideTabs()
{
    if (m_sideTabs != nullptr)
        return;
    m_sideTabs = new QTabWidget(this);
    m_sideTabs->setObjectName(QStringLiteral("SidePanelTabs"));
    m_sideTabs->setDocumentMode(true);
    theme::styleDynamic(m_sideTabs, [this]() {
        m_sideTabs->setStyleSheet(QStringLiteral(
                                      "QTabWidget::pane { border: none; }"
                                      "QTabBar::tab { background: transparent; color: %1; padding: 5px 12px;"
                                      " border: none; border-bottom: 2px solid transparent; }"
                                      "QTabBar::tab:selected { color: %2; border-bottom: 2px solid %3; }")
                                      .arg(theme::cssRgba(theme::textAlpha(65)), theme::accent700().name(),
                                           theme::accent().name()));
    });
    setSidePanel(m_sideTabs);
    connect(m_sideTabs, &QTabWidget::currentChanged, this, [this]() {
        // 用户点了抽屉里的另一个页签——状态栏两个按钮的勾选状态要跟着换。
        emit sidePanelVisibilityChanged(m_sidePanel != nullptr && m_sidePanel->isVisible());
    });
}

void TerminalSessionBase::insertSidePanelTab(int index, QWidget *page, const QString &title, bool filePanel)
{
    ensureSideTabs();
    index = qBound(0, index, m_sideTabs->count());
    // 插入点之后的下标整体后移。
    if (m_fileTabIndex >= index)
        ++m_fileTabIndex;
    if (m_aiTabIndex >= index)
        ++m_aiTabIndex;
    m_sideTabs->insertTab(index, page, title);
    // 只有一个页签时不显示页签条：本地终端只有 AI 页，顶着一条"AI 助手"
    // 的标签条纯属浪费高度；SSH 有两个页签时它才是必要的。
    m_sideTabs->tabBar()->setVisible(m_sideTabs->count() > 1);
    if (filePanel)
        m_fileTabIndex = index;
    else if (page == m_aiPanel)
        m_aiTabIndex = index;
}

void TerminalSessionBase::addSidePanelTab(QWidget *page, const QString &title, bool filePanel)
{
    ensureSideTabs();
    insertSidePanelTab(m_sideTabs->count(), page, title, filePanel);
}

void TerminalSessionBase::setSidePanelShown(bool shown)
{
    if (m_sidePanel == nullptr)
        return;
    if (m_sidePanel->isVisible() == shown)
        return;
    m_sidePanel->setVisible(shown);
    applySplitterSizes();
    emit sidePanelVisibilityChanged(shown);
}

void TerminalSessionBase::setSidePanelVisible(bool visible)
{
    if (m_sideTabs == nullptr || m_fileTabIndex < 0)
        return;
    if (visible) {
        m_sideTabs->setCurrentIndex(m_fileTabIndex);
        setSidePanelShown(true);
    } else if (m_sideTabs->currentIndex() == m_fileTabIndex) {
        setSidePanelShown(false);
    }
}

void TerminalSessionBase::applySplitterSizes()
{
    if (m_sidePanel == nullptr || !m_sidePanel->isVisible())
        return;
    const int total = m_splitter->width();
    const int panel = qBound(260, m_sidePanelWidth, 560);
    m_splitter->setSizes(m_sidePanelOnLeft ? QList<int>{panel, total - panel}
                                           : QList<int>{total - panel, panel});
}

bool TerminalSessionBase::sidePanelVisible() const
{
    return m_sidePanel != nullptr && m_sidePanel->isVisible() && m_sideTabs != nullptr
           && m_fileTabIndex >= 0 && m_sideTabs->currentIndex() == m_fileTabIndex;
}

bool TerminalSessionBase::assistantVisible() const
{
    return m_sidePanel != nullptr && m_sidePanel->isVisible() && m_sideTabs != nullptr
           && m_aiTabIndex >= 0 && m_sideTabs->currentIndex() == m_aiTabIndex;
}

void TerminalSessionBase::setAssistantVisible(bool visible)
{
    if (m_aiPanel == nullptr || m_sideTabs == nullptr)
        return;
    if (visible) {
        m_sideTabs->setCurrentIndex(m_aiTabIndex);
        setSidePanelShown(true);
        m_aiPanel->focusInput();
    } else if (m_sideTabs->currentIndex() == m_aiTabIndex) {
        setSidePanelShown(false);
    }
}

void TerminalSessionBase::setAssistantNote(const QString &note)
{
    m_assistantNote = note;
}

QString TerminalSessionBase::assistantContext() const
{
    QStringList parts;
    if (!m_assistantNote.isEmpty())
        parts << QStringLiteral("【目标环境】\n") + m_assistantNote;

    const QString selected = m_term->selectedText().trimmed();
    if (!selected.isEmpty())
        parts << QStringLiteral("【选中内容】\n") + selected;

    // 用终端控件自己导出的纯文本（可见屏幕，已去掉行尾空白）。只保留最后
    // 60 行：终端里可能滚着几万行日志，全发给模型既贵又没用。
    QString screen = m_term->debugScreenText();
    const QStringList lines = screen.split(QLatin1Char('\n'));
    if (lines.size() > 60)
        screen = lines.mid(lines.size() - 60).join(QLatin1Char('\n'));
    screen = screen.trimmed();
    if (!screen.isEmpty())
        parts << QStringLiteral("【最近终端输出】\n") + screen;

    return parts.join(QStringLiteral("\n\n"));
}

void TerminalSessionBase::askAssistant(const QString &prefill)
{
    if (m_aiPanel == nullptr)
        return;
    setAssistantVisible(true);
    m_aiPanel->prefillQuestion(prefill);
}

void TerminalSessionBase::insertAssistantCommand(const QString &command)
{
    if (m_term == nullptr || command.isEmpty())
        return;
    m_term->insertText(command);
    m_term->setFocus();
}

bool TerminalSessionBase::insertCommandText(const QString &text)
{
    if (m_term == nullptr || text.isEmpty())
        return false;
    m_term->insertText(text);
    m_term->setFocus();
    return true;
}

void TerminalSessionBase::insertSnippet(const Snippet &snippet)
{
    QHash<QString, QString> values;
    if (!promptSnippetValues(snippet, this, &values))
        return;
    insertCommandText(renderSnippet(snippet.command, values));
}

void TerminalSessionBase::configureAndStart(const LaunchParams &params)
{
    setTitleInternal(params.initialTitle);
    resetEndedBar();
    if (!m_term->start(params.program, params.workingDirectory)) {
        setState(ConnectionState::Failed);
        return;
    }
    // 本地终端没有独立于"进程起没起来"的握手过程，直接标记已连接。
    setState(ConnectionState::Connected);
}

void TerminalSessionBase::startExternalStream(const QString &initialTitle)
{
    setTitleInternal(initialTitle);
    resetEndedBar();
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

void TerminalSessionBase::setEndedBar(const QString &text, bool showReconnect)
{
    if (m_endedLabel != nullptr)
        m_endedLabel->setText(text);
    if (m_reconnectButton != nullptr)
        m_reconnectButton->setVisible(showReconnect);
}

void TerminalSessionBase::resetEndedBar()
{
    m_finishHandled = false;
    if (m_endedBar)
        m_endedBar->hide();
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
    // 远端 shell 的 OSC 标题对 SSH 来说没有辨识度（见 usesShellTitle()）。
    if (!usesShellTitle())
        return;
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
        menu.addAction(tr("复制\t%1").arg(registry.current(QStringLiteral("terminal.copy")).toString()));
    copyAction->setEnabled(hasSelection);
    connect(copyAction, &QAction::triggered, m_term, &TermWidget::copySelection);
    QAction *pasteAction =
        menu.addAction(tr("粘贴\t%1").arg(registry.current(QStringLiteral("terminal.paste")).toString()));
    connect(pasteAction, &QAction::triggered, m_term, &TermWidget::pasteFromClipboard);

    menu.addSeparator();
    if (hasSelection) {
        // 新文档反正是刚建的，选中的文字直接写进正文，不用再让用户自己在编辑器
        // 里 Ctrl+V 一遍。sourceHost 直接用 tabTitle()——SSH 现在是连接名
        // （见 usesShellTitle()），本地终端是 shell 标题；两者都不用另外去查
        // ConnectionProfile。
        // 顺手也复制一份到系统剪贴板，用户还想粘到别处用得上。
        const QString selectedText = m_term->selectedText();
        connect(menu.addAction(tr("保存到知识库")), &QAction::triggered, this, [this, selectedText]() {
            m_term->copySelection();
            emit kbSaveNewRequested(m_title, selectedText);
        });
    }

    if (m_aiPanel != nullptr) {
        menu.addSeparator();
        QAction *aiAction = menu.addAction(tr("AI 助手"));
        connect(aiAction, &QAction::triggered, this, [this]() { setAssistantVisible(true); });
        if (hasSelection) {
            // 选中内容已经由上下文提供器带上，这里只需要预填问题——不自动
            // 发送，用户看一眼再决定。
            QAction *explainAction = menu.addAction(tr("让 AI 解释选中内容"));
            connect(explainAction, &QAction::triggered, this, [this]() {
                setAssistantVisible(true);
                m_aiPanel->prefillQuestion(tr("解释这段内容，如果是报错请给出修复命令。"));
            });
        }
    }

    // 命令片段：全局一份 store，右键就能插。列表只放前 20 条，再多就引导去
    // 管理窗口——一个右键菜单里塞几百条片段没法用。
    if (m_snippetStore != nullptr) {
        menu.addSeparator();
        QMenu *snippets = menu.addMenu(tr("命令片段"));
        snippets->setToolTipsVisible(true);
        QVector<Snippet> list = m_snippetStore->snippets();
        std::sort(list.begin(), list.end(), [](const Snippet &a, const Snippet &b) {
            return a.name.localeAwareCompare(b.name) < 0;
        });
        const int shown = qMin(list.size(), 20);
        for (int i = 0; i < shown; ++i) {
            const Snippet snippet = list.at(i);
            QAction *action = snippets->addAction(snippet.name);
            if (!snippet.description.isEmpty())
                action->setToolTip(snippet.description);
            connect(action, &QAction::triggered, this, [this, snippet]() { insertSnippet(snippet); });
        }
        if (list.isEmpty()) {
            QAction *empty = snippets->addAction(tr("还没有片段"));
            empty->setEnabled(false);
        } else if (list.size() > shown) {
            QAction *more = snippets->addAction(tr("还有 %1 条…").arg(list.size() - shown));
            connect(more, &QAction::triggered, this, [this]() { emit manageSnippetsRequested(); });
        }
        snippets->addSeparator();
        QAction *manage = snippets->addAction(tr("管理命令片段…"));
        connect(manage, &QAction::triggered, this, [this]() { emit manageSnippetsRequested(); });
    }

    appendContextMenuActions(&menu);

    // 远程协助入口。放在最后、且跟上面几项隔一条分隔线：它改变的是"别的东西"
    // （把这一屏分享给别人、乃至让别人能操作），跟复制/粘贴/存到知识库不是一
    // 类动作，不该混在一串里。canBeShared() 为假时整项不出现（不是灰着）。
    if (canBeShared()) {
        menu.addSeparator();
        QAction *shareAction = menu.addAction(tr("共享给团队成员…"));
        connect(shareAction, &QAction::triggered, this, &SessionView::shareRequested);
    }

    menu.exec(m_term->mapToGlobal(pos));
}


void TerminalSessionBase::buildFindBar()
{
    if (m_term == nullptr || m_findBar != nullptr)
        return;

    m_findBar = new QWidget(m_term);
    m_findBar->setObjectName(QStringLiteral("FindBar"));
    auto *layout = new QHBoxLayout(m_findBar);
    layout->setContentsMargins(8, 4, 8, 4);
    layout->setSpacing(4);

    m_findEdit = new QLineEdit(m_findBar);
    m_findEdit->setPlaceholderText(tr("在终端中查找"));
    m_findEdit->setClearButtonEnabled(true);
    m_findEdit->setFixedWidth(220);
    layout->addWidget(m_findEdit);

    auto *prev = new QToolButton(m_findBar);
    prev->setText(QStringLiteral("↑"));
    prev->setToolTip(tr("上一处"));
    auto *next = new QToolButton(m_findBar);
    next->setText(QStringLiteral("↓"));
    next->setToolTip(tr("下一处"));
    auto *close = new QToolButton(m_findBar);
    close->setText(tr("关闭"));
    for (QToolButton *button : {prev, next, close}) {
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(button);
    }

    connect(m_findEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (text.isEmpty())
            m_term->clearSearchSelection();
        else
            m_term->findText(text, true);
    });
    connect(m_findEdit, &QLineEdit::returnPressed, this,
            [this]() { m_term->findText(m_findEdit->text(), true); });
    connect(prev, &QToolButton::clicked, this,
            [this]() { m_term->findText(m_findEdit->text(), false); });
    connect(next, &QToolButton::clicked, this,
            [this]() { m_term->findText(m_findEdit->text(), true); });
    connect(close, &QToolButton::clicked, this, &TerminalSessionBase::hideFindBar);

    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), m_findBar);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &TerminalSessionBase::hideFindBar);
    auto *shiftEnter = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Return), m_findBar);
    shiftEnter->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shiftEnter, &QShortcut::activated, this,
            [this]() { m_term->findText(m_findEdit->text(), false); });

    m_findBar->hide();
    m_term->installEventFilter(this);
    m_findEdit->installEventFilter(this);

    auto *findShortcut = new QShortcut(QKeySequence::Find, this);
    findShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(findShortcut, &QShortcut::activated, this, &TerminalSessionBase::showFindBar);
}

void TerminalSessionBase::showFindBar()
{
    if (m_findBar == nullptr)
        return;
    repositionFindBar();
    m_findBar->show();
    m_findBar->raise();
    m_findEdit->setFocus(Qt::ShortcutFocusReason);
    m_findEdit->selectAll();
}

void TerminalSessionBase::hideFindBar()
{
    if (m_findBar == nullptr)
        return;
    m_findBar->hide();
    m_term->clearSearchSelection();
    m_term->setFocus(Qt::OtherFocusReason);
}

void TerminalSessionBase::repositionFindBar()
{
    if (m_findBar == nullptr || m_term == nullptr)
        return;
    m_findBar->adjustSize();
    m_findBar->move(qMax(8, m_term->width() - m_findBar->width() - 12), 10);
}

bool TerminalSessionBase::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_term && event->type() == QEvent::Resize && m_findBar != nullptr && m_findBar->isVisible())
        repositionFindBar();
    // 查找框里的 Enter 必须在这里吃掉：QLineEdit 的 returnPressed 有时还会让
    // 事件继续冒泡到终端，导致按回车查找的同时给 shell 发了一个换行。
    if (watched == m_findEdit && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            const bool forward = !(keyEvent->modifiers() & Qt::ShiftModifier);
            m_term->findText(m_findEdit->text(), forward);
            return true;
        }
        if (keyEvent->key() == Qt::Key_Escape) {
            hideFindBar();
            return true;
        }
    }
    return SessionView::eventFilter(watched, event);
}


void TerminalSessionBase::checkInteractivePrompt()
{
    if (!QSettings().value(QStringLiteral("terminal/notifyInteractivePrompt"), true).toBool())
        return;
    // 只有用户看不到当前终端时才打扰：窗口不在前台、已最小化到托盘，或者
    // 当前会话在别的 tab（isVisible() 为 false）。
    if (isVisible() && window() != nullptr && window()->isActiveWindow())
        return;
    const terminalprompt::Kind kind = terminalprompt::detect(m_recentOutput);
    if (kind == terminalprompt::Kind::None)
        return;
    const QString fingerprint = QString::number(static_cast<int>(kind)) + QLatin1Char(':')
                                + m_recentOutput.right(200);
    if (fingerprint == m_promptNotified)
        return;
    if (TrayIcon::instance() == nullptr)
        return;
    m_promptNotified = fingerprint;
    QString kindText;
    switch (kind) {
    case terminalprompt::Kind::Confirmation: kindText = tr("确认提示"); break;
    case terminalprompt::Kind::Choice: kindText = tr("选项确认"); break;
    case terminalprompt::Kind::Password: kindText = tr("密码/验证码"); break;
    case terminalprompt::Kind::Generic: kindText = tr("等待按键"); break;
    case terminalprompt::Kind::None: break;
    }
    TrayIcon::instance()->notify(tabTitle(), tr("终端正在等待输入：%1").arg(kindText));
}

void TerminalSessionBase::notifyCommandFinished(int exitCode, qint64 elapsedMs)
{
    QSettings settings;
    if (!settings.value(QStringLiteral("terminal/notifyLongCommand"), true).toBool())
        return;
    const qint64 thresholdMs =
        qint64(settings.value(QStringLiteral("terminal/notifyLongCommandSecs"), 10).toInt()) * 1000;
    const bool active = window() != nullptr && window()->isActiveWindow();
    if (elapsedMs < thresholdMs && active)
        return;
    if (TrayIcon::instance() == nullptr)
        return;
    const QString state = exitCode == 0 ? tr("成功") : tr("失败（退出码 %1）").arg(exitCode);
    TrayIcon::instance()->notify(tabTitle(), tr("命令%1 · 耗时 %2 秒").arg(state).arg(elapsedMs / 1000.0, 0, 'f', 1));
}

void TerminalSessionBase::enableAssistantTools()
{
    if (m_aiPanel == nullptr)
        return;
    m_aiPanel->setToolRunner([this](const QString &command, AiPanel::ToolDone done) {
        return runAssistantTool(command, std::move(done));
    });
}

bool TerminalSessionBase::runAssistantTool(const QString &command, AssistantToolDone done)
{
    Q_UNUSED(command)
    if (done) {
        done(false, -1,
             tr("当前会话不支持在目标机上执行工具；AI 工具调用只对 SSH 会话开放。"));
    }
    return false;
}

bool TerminalSessionBase::isRecording() const
{
    return m_recorder.isRecording();
}

void TerminalSessionBase::toggleRecording()
{
    if (m_recorder.isRecording()) {
        stopRecording(true);
        return;
    }
    if (!m_recordingWarningShown && !QSettings().value(QStringLiteral("recordings/warned"), false).toBool()) {
        const auto reply = QMessageBox::warning(
            this, tr("开始录制会话"),
            tr("录制会保存终端输出（包括命令回显），可能包含敏感信息。\n"
               "密码输入不会回显，但屏幕上出现的其他密钥/令牌会被录下来。\n\n"
               "文件存在本机，权限 0600。继续吗？"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return;
        QSettings().setValue(QStringLiteral("recordings/warned"), true);
    }
    m_recordingWarningShown = true;
    startRecording();
}

void TerminalSessionBase::startRecording()
{
    if (m_recorder.isRecording())
        return;
    RecordingMetadata metadata;
    metadata.sessionTitle = tabTitle();
    metadata.protocol = SessionView::protocolCode(protocol());
    metadata.user = qEnvironmentVariable("USER");
    if (metadata.user.isEmpty())
        metadata.user = qEnvironmentVariable("USERNAME");
    metadata.host = recordingTarget();
    metadata.appVersion = QCoreApplication::applicationVersion();
    QString error;
    const int cols = m_term != nullptr ? m_term->gridColumns() : 80;
    const int rows = m_term != nullptr ? m_term->gridRows() : 24;
    if (!m_recorder.start(RecordingStore::defaultDirectory(), metadata, cols, rows, &error)) {
        QMessageBox::warning(this, tr("录制失败"), error);
        return;
    }
    emit recordingChanged(true, m_recorder.filePath());
}

void TerminalSessionBase::stopRecording(bool notify)
{
    if (!m_recorder.isRecording())
        return;
    const QString path = m_recorder.filePath();
    m_recorder.stop();
    emit recordingChanged(false, path);
    if (notify) {
        QMessageBox::information(
            this, tr("录制已保存"),
            tr("文件：%1\n\n这是 asciinema 兼容的 .cast 文件，可在录制列表里导出审计 JSON。")
                .arg(QDir::toNativeSeparators(path)));
    }
}
