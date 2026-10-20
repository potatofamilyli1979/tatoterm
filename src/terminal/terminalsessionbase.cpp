#include "terminal/terminalsessionbase.h"

#include <QAction>
#include <QHBoxLayout>
#include <QSettings>
#include <QStyle>
#include <QSplitter>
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

void TerminalSessionBase::setSidePanelVisible(bool visible)
{
    if (m_sidePanel == nullptr)
        return;
    if (m_sidePanel->isVisible() == visible)
        return;
    m_sidePanel->setVisible(visible);
    applySplitterSizes();
    emit sidePanelVisibilityChanged(visible);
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
    return m_sidePanel != nullptr && m_sidePanel->isVisible();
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
        // 里 Ctrl+V 一遍。sourceHost 直接用 tabTitle()——SSH 已经是 user@host
        // 这种形式，本地终端是 shell 标题，都不用另外去查 ConnectionProfile。
        // 顺手也复制一份到系统剪贴板，用户还想粘到别处用得上。
        const QString selectedText = m_term->selectedText();
        connect(menu.addAction(tr("保存到知识库")), &QAction::triggered, this, [this, selectedText]() {
            m_term->copySelection();
            emit kbSaveNewRequested(m_title, selectedText);
        });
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
