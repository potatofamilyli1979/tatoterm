#include "terminal/terminalsessionbase.h"

#include <qtermwidget.h>

#include <QFontDatabase>
#include <QFontInfo>
#include <QMenu>
#include <QVBoxLayout>

#include "style/theme.h"

namespace {

// 系统"等宽"字体别名在某些发行版上会解析到类似 Noto Sans Mono CJK 这种
// 中日韩合并字体——这类字体虽然名字里带 Mono，但 QFontInfo::fixedPitch()
// 实测为 false，且 averageCharWidth()(约等于全角 CJK 字符宽度)跟西文字符
// 实际 advance(半角宽度)对不上，QTermWidget 按前者算终端格子宽度、按字体
// 实际 metrics 画字符，两者不一致就会出现西文字符错位重叠。实测过：
// DejaVu Sans Mono/Liberation Mono/Noto Mono 这类纯等宽字体
// fixedPitch()==true 且 avgW==每个字符的 advance，渲染正常。所以这里在拿到
// 系统默认等宽字体后先验一遍 fixedPitch()，不是真正等宽就换一个已知没问题
// 的等宽字体顶上，而不是无条件信任"系统默认"这个别名。
QFont resolveTerminalMonoFont(int pointSize)
{
    QFont systemFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    systemFont.setPointSize(pointSize);
    if (QFontInfo(systemFont).fixedPitch())
        return systemFont;

    static const QStringList kFallbacks = {
        QStringLiteral("DejaVu Sans Mono"),
        QStringLiteral("Liberation Mono"),
        QStringLiteral("Noto Mono"),
        QStringLiteral("Consolas"),
        QStringLiteral("Menlo"),
    };
    for (const QString &family : kFallbacks) {
        QFont candidate(family, pointSize);
        if (QFontInfo(candidate).fixedPitch())
            return candidate;
    }
    return systemFont;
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
    m_term->setTerminalFont(resolveTerminalMonoFont(11));
    // 显式选一个配色方案，不留空——留空时的兜底颜色不确定，配合 Phase 0
    // 那次误用全局 QSS 的坑实测出来是整块空白看不见任何内容，见
    // style/theme.h 里 applyBasePalette() 的注释。setColorScheme() 接受
    // 一个完整路径(见 qtermwidget.h 的文档注释)，直接指到打包进资源文件
    // 的 TatoTerm.colorscheme(assets/qss.qrc)，对应设计稿的 accent-900
    // 墨底配色。
    m_term->setColorScheme(QStringLiteral(":/colorschemes/TatoTerm.colorscheme"));
    m_term->setHistorySize(10000);
    // 对应交互规格"粘贴超过 3 行或含换行时，终端先给一次确认"——QTermWidget
    // 自带这个能力，不用自己在 keyPressEvent/剪贴板信号里重新实现一遍。
    m_term->setConfirmMultilinePaste(true);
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

    layout->addWidget(m_term);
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
    if (m_autoCloseTabOnFinish)
        emit closeRequested();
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

    QMenu menu(m_term);
    QAction *copyAction = menu.addAction(QStringLiteral("复制\tCtrl+⇧+C"));
    copyAction->setEnabled(hasSelection);
    connect(copyAction, &QAction::triggered, m_term, &QTermWidget::copyClipboard);
    QAction *pasteAction = menu.addAction(QStringLiteral("粘贴\tCtrl+⇧+V"));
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
