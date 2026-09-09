#include "terminal/terminalsessionbase.h"

#include <qtermwidget.h>

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QMenu>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include "app/shortcutregistry.h"
#include "style/theme.h"
#include "terminal/terminalfontsettings.h"

namespace {

// resolveTerminalMonoFont()/settingsTerminalFont() 抽到了
// terminal/terminalfontsettings.h/.cpp——TermWidget(实验性引擎，见
// terminal/experimental/termwidget.h)要用同一份字体解析逻辑，不重复实现，见
// 那边的说明。下面这几个 settings* 辅助函数把设置页(SettingsTerminalPage)
// 写进 QSettings 的 terminal/ 域读出来，键名约定跟 src/core/syncclient.cpp
// 建立的 "<domain>/<camelCaseKey>" 一致。只有新开的 tab 才读一次(构造函数
// 里)，已经开着的 tab 不会动态跟着设置变——这是这一轮明确认可的验证惯例，见
// Phase 6d 计划"终端页"验证方式那条。

// 配色方案：terminal/colorScheme 为空或者显式等于内置默认名字时，走原来
// 硬编码的资源路径(TatoTerm.colorscheme 不是通过 QTermWidget 的
// "已安装配色方案"目录发现的，是打包进 qrc 的资源文件，不能只传名字给
// setColorScheme()，见其构造函数原来的注释)；其余情况直接把设置页从
// QTermWidget::availableColorSchemes() 里选出的名字原样传下去。
QString settingsTerminalColorScheme()
{
    QSettings settings;
    const QString scheme = settings.value(QStringLiteral("terminal/colorScheme")).toString();
    if (scheme.isEmpty() || scheme == QStringLiteral("TatoTerm"))
        return QStringLiteral(":/colorschemes/TatoTerm.colorscheme");
    return scheme;
}

// 光标形状：terminal/cursorShape 是字符串("block"/"bar"/"underline")而不是
// 直接存 int——设置页用字符串在 QSettings 里更好读/不容易因为枚举顺序变化
// 错位，映射到 QTermWidget 需要的 Konsole::Emulation::KeyboardCursorShape
// 在这里做。design 稿"竖线"对应 IBeamCursor(逻辑上是竖线光标)。
QTermWidget::KeyboardCursorShape settingsTerminalCursorShape()
{
    QSettings settings;
    const QString shape = settings.value(QStringLiteral("terminal/cursorShape"), QStringLiteral("block")).toString();
    if (shape == QStringLiteral("bar"))
        return QTermWidget::KeyboardCursorShape::IBeamCursor;
    if (shape == QStringLiteral("underline"))
        return QTermWidget::KeyboardCursorShape::UnderlineCursor;
    return QTermWidget::KeyboardCursorShape::BlockCursor;
}

} // namespace

TerminalSessionBase::TerminalSessionBase(QWidget *parent) : SessionView(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // startnow=0：LaunchParams 配好之后由 configureAndStart() 显式
    // startShellProgram()，不用构造函数自带的"立即用默认参数启动"路径。
    m_term = new QTermWidget(0, this);
    m_term->setObjectName(QStringLiteral("TerminalHost"));
    // 终端字体用系统默认等宽字体(而不是 theme::monoFont() 那套 UI 品牌字体
    // 列表)——用户明确要求终端跟着系统走，UI chrome(状态栏/知识库等)继续用
    // theme::monoFont()，两者语义不同，不能共用一个函数。resolveTerminalMonoFont()
    // 顺带避开"系统默认"解析到非真等宽 CJK 合并字体时的错位重叠问题，见其注释。
    // (另见 assets/qss/tatoterm-light.qss 里 #TerminalHost 的排除规则——光有
    // 这里选对字体还不够，全局 QSS 的 QWidget 字体规则会通过继承渗透进
    // QTermWidget 内部子控件，两处要配合着看。)
    // 字体/配色/光标/回滚行数/粘贴确认全部改成从 QSettings 的 terminal/ 域读
    // (设置页 SettingsTerminalPage 写进去的)，只在没有显式设置时保留原来的
    // 硬编码默认值——见上面几个 settingsTerminal*() 辅助函数的注释。
    m_term->setTerminalFont(settingsTerminalFont());
    // 这里设一遍还不够——用离屏渲染实测验证过：QTermWidget 内部真正画字符的
    // 子控件没有自己的 objectName，会被上面提到的 #TerminalHost * 那条 QSS
    // 规则匹配到；这条规则的样式在控件第一次真正显示(被加进 tab 的
    // QStackedWidget、这个 tab 变成当前激活 tab)时才由 Qt 的样式引擎 polish
    // 一遍，会用 QSS 里那个泛化的 "monospace" 关键字把这里刚设好的具体字体
    // 族(比如用户在设置页选的 Courier 10 Pitch)整个覆盖掉——构造函数这个
    // 时间点控件还没显示过，setTerminalFont() 设进去的值堵不住这次事后
    // 覆盖。实测过：显示之后再补设一次就不会再被覆盖(没有第二次 polish 把它
    // 冲掉)，所以延后到下一轮事件循环(这时候 addSession() 已经把这个 tab
    // 加进 stack、切成当前 tab，控件已经真正显示过一次)重新设一遍。
    QTimer::singleShot(0, this, [this]() { m_term->setTerminalFont(settingsTerminalFont()); });
    // 显式选一个配色方案，不留空——留空时的兜底颜色不确定，配合 Phase 0
    // 那次误用全局 QSS 的坑实测出来是整块空白看不见任何内容，见
    // style/theme.h 里 applyBasePalette() 的注释。setColorScheme() 接受
    // 一个完整路径或者 availableColorSchemes() 里的名字(见 qtermwidget.h 的
    // 文档注释)，默认情况下(没设置过)仍然指到打包进资源文件的
    // TatoTerm.colorscheme(assets/qss.qrc)，对应设计稿的 accent-900 墨底配色。
    m_term->setColorScheme(settingsTerminalColorScheme());
    {
        QSettings settings;
        m_term->setHistorySize(settings.value(QStringLiteral("terminal/scrollbackLines"), 10000).toInt());
        // 对应交互规格"粘贴超过 3 行或含换行时，终端先给一次确认"——QTermWidget
        // 自带这个能力，不用自己在 keyPressEvent/剪贴板信号里重新实现一遍。
        m_term->setConfirmMultilinePaste(
            settings.value(QStringLiteral("terminal/confirmMultilinePaste"), true).toBool());
        m_term->setKeyboardCursorShape(settingsTerminalCursorShape());
        m_term->setBlinkingCursor(settings.value(QStringLiteral("terminal/cursorBlink"), false).toBool());
        // 设置页"终端 · 选中即复制"——QTermWidget 没有直接对应的开关，用
        // copyAvailable(选区非空时为 true)顺手调 copyClipboard()凑出同样的
        // 效果(选中即写进系统剪贴板，不需要再按 Ctrl+⇧+C)。
        if (settings.value(QStringLiteral("terminal/copyOnSelect"), false).toBool()) {
            connect(m_term, &QTermWidget::copyAvailable, this, [this](bool available) {
                if (available)
                    m_term->copyClipboard();
            });
        }
    }
    m_term->setTrimPastedTrailingNewlines(true);
    // false：子进程退出后终端画面保留最后一屏(ssh 认证失败之类的报错就印
    // 在上面)，不要连画面一起收掉——之前设成 true，配合 handleFinished()
    // 立刻摘 tab，实测效果是报错一闪而过、tab 跟着消失，用户根本看不清
    // 发生了什么，只看到"整个东西没了"。
    m_term->setAutoClose(false);

    connect(m_term, &QTermWidget::finished, this, &TerminalSessionBase::handleFinished);
    connect(m_term, &QTermWidget::titleChanged, this, &TerminalSessionBase::handleTitleChanged);

    // 接管右键菜单——QTermWidget 自己如果有内置右键行为，Qt::CustomContextMenu
    // 策略会完全接管(标准 Qt 语义)，见头文件 showContextMenu() 的注释。
    m_term->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_term, &QWidget::customContextMenuRequested, this, &TerminalSessionBase::showContextMenu);

    // 抢在 QTermWidget 自己的按键处理之前拦截"复制"/"粘贴"——见头文件
    // eventFilter() 声明处的注释和 shortcutregistry.h 的说明。
    m_term->installEventFilter(this);

    layout->addWidget(m_term);

    // 会话结束提示条。交互规格"连接生命周期"一节明确要求状态只在 tab 标记、
    // 状态栏、会话内提示三处表达，**不弹全局对话框**——所以这是一条贴在终端
    // 上方的窄条，不是 QMessageBox。默认隐藏，子进程退出时才出现，见
    // handleFinished()。
    //
    // 只给"重连"和"关闭"两个动作。规格里 FAILED 态还有第三个"编辑连接"，
    // 但那个要区分"正常退出"和"异常退出"才有意义，而 QTermWidget 没有把退出
    // 码暴露出来(Session::done() 拿到了 exitCode，但 finished() signal 不带
    // 参数，中间也没有别的 API)——拿不到退出码就没法区分，与其猜一个，不如
    // 先不做这个入口，需要改配置从连接管理器进是通的。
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
    m_term->setShellProgram(params.program);
    if (!params.args.isEmpty())
        m_term->setArgs(params.args);
    if (!params.workingDirectory.isEmpty())
        m_term->setWorkingDirectory(params.workingDirectory);
    setTitleInternal(params.initialTitle);
    m_term->startShellProgram();

    // 本地/SSH 会话都没有独立于"子进程起来了没"的握手信号可观察——SSH 真正
    // 意义上的 CONNECTING/FAILED 区分需要结构化的协议反馈，只有我们自己
    // 实现协议握手的 RDP/SPICE/VNC(Phase 2-4)才有；这里直接标记 Connected，
    // 更细的状态机是 Phase 5 的工作(见 docs/ARCHITECTURE.md)。
    setState(ConnectionState::Connected);

    // 见头文件里 m_exitPoll 的注释：QTermWidget::finished() 在我们这个配置下
    // 永远不发，退出得自己轮询。1 秒一次——这个信息只用来更新 tab 标记和显示
    // "重连"入口，不需要更及时；开销是一次 getShellPID()(读一个成员变量)。
    if (!m_exitPoll) {
        m_exitPoll = new QTimer(this);
        m_exitPoll->setInterval(1000);
        connect(m_exitPoll, &QTimer::timeout, this, &TerminalSessionBase::pollShellExit);
    }
    m_sawLivePid = false;
    m_exitPoll->start();
    if (m_endedBar)
        m_endedBar->hide();
}

void TerminalSessionBase::pollShellExit()
{
    const int pid = m_term ? m_term->getShellPID() : 0;
    if (pid > 0) {
        m_sawLivePid = true;
        return;
    }
    if (!m_sawLivePid)
        return; // 还没起来，不是"退出了"
    m_exitPoll->stop();
    handleFinished();
}

void TerminalSessionBase::setState(ConnectionState state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(m_state);
}

void TerminalSessionBase::handleFinished()
{
    setState(ConnectionState::Closed);
    // 是否自动关 tab 由 setAutoCloseTabOnFinish() 决定，见 .h 里的注释：
    // 本地终端默认自动关(敲 exit 符合直觉)，SSH 关掉这个开关，让报错留在
    // 画面上。按退出码区分正常/异常退出、FAILED 态给"重试/编辑连接/关闭"
    // 三个动作，是交互规格"05 结束"一节定义的完整状态机，属于 Phase 5 的
    // 工作(见 docs/ARCHITECTURE.md)，这里先用这个简单开关解决更紧迫的
    // "看不到发生了什么就没了"的问题。
    if (m_autoCloseTabOnFinish) {
        emit closeRequested();
        return;
    }
    // 不自动关 tab 的(SSH)：画面停在最后一屏，上面浮一条提示 + 重连入口。
    // 之前这里什么都不做，用户只能看着一个再也不响应的终端，既没有"这已经
    // 断了"的明确信号，也没有恢复手段。
    if (m_endedBar)
        m_endedBar->show();
}

void TerminalSessionBase::handleTitleChanged()
{
    const QString t = m_term->title();
    if (!t.isEmpty())
        setTitleInternal(t);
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
    // "打开知识库"(无选区时的入口)已经去掉——点了没反应，且知识库本来就能从
    // IconRail 直接进，这里再放一个入口没有意义。现在菜单只在有选区时多一项
    // "保存到知识库"。
    const bool hasSelection = !m_term->selectedText().isEmpty();

    auto &registry = ShortcutRegistry::instance();
    QMenu menu(m_term);
    QAction *copyAction =
        menu.addAction(QStringLiteral("复制\t%1").arg(registry.current(QStringLiteral("terminal.copy")).toString()));
    copyAction->setEnabled(hasSelection);
    connect(copyAction, &QAction::triggered, m_term, &QTermWidget::copyClipboard);
    QAction *pasteAction =
        menu.addAction(QStringLiteral("粘贴\t%1").arg(registry.current(QStringLiteral("terminal.paste")).toString()));
    connect(pasteAction, &QAction::triggered, m_term, &QTermWidget::pasteClipboard);

    menu.addSeparator();
    if (hasSelection) {
        // 新文档反正是刚建的，选中的文字直接写进正文，不用再让用户自己在
        // 编辑器里 Ctrl+V 一遍——"加入现有知识库"已经去掉(文档已存在的情况下
        // 跟"复制"没有实质区别，不是一个有意义的独立入口)。sourceHost 直接用
        // tabTitle()——SSH 已经是"user@host"这种形式，本地终端是 shell 标题，
        // 都不用另外去查 ConnectionProfile。顺手也复制一份到系统剪贴板，
        // 用户还想粘到别处用得上。
        const QString selectedText = m_term->selectedText();
        connect(menu.addAction(QStringLiteral("保存到知识库")), &QAction::triggered, this, [this, selectedText]() {
            m_term->copyClipboard();
            emit kbSaveNewRequested(m_title, selectedText);
        });
    }

    menu.exec(m_term->mapToGlobal(pos));
}

bool TerminalSessionBase::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_term && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const QKeySequence pressed(keyEvent->keyCombination());
        auto &registry = ShortcutRegistry::instance();
        // 现读、不缓存——每个终端 tab 各自的这个 eventFilter 都会实时看到
        // 设置页刚改完的值，不需要额外订阅 shortcutChanged。
        if (!pressed.isEmpty() && pressed == registry.current(QStringLiteral("terminal.copy"))) {
            m_term->copyClipboard();
            return true;
        }
        if (!pressed.isEmpty() && pressed == registry.current(QStringLiteral("terminal.paste"))) {
            m_term->pasteClipboard();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}
