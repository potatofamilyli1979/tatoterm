#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QFontMetrics>
#include <QVector>
#include <QWidget>

#include <QRect>

#include <deque>

extern "C" {
// Windows SDK 的 rpcndr.h 里有一句 `#define small char`（MIDL 生成代码用的老
// 类型别名），而 vterm.h 的 VTermScreenCellAttrs 里恰好有个位域就叫 `small`——
// 宏替换之后变成 `unsigned int char : 1;`，报 C2632"int 后面的 char 非法"。
// windows.h 是间接进来的(libssh 头文件 -> winsock2.h -> windows.h -> rpcndr.h)，
// 只要某个 .cpp 先 include 了 ssh/sshworker.h 再 include 本头文件就会中招，
// 实测是 sshsession.cpp 和 moc 汇总文件。本项目没有任何代码用到那个宏。
#ifdef small
#undef small
#endif
#include <vterm.h>
}

class IPtyProcess;
class QScrollBar;
class QTimer;

// ptyqt(跨平台 PTY) + libvterm(VT100 解析) + 自己的 QWidget 渲染，探路"能不能
// 拼出一个不依赖 QTermWidget 的终端控件"，见 docs/ARCHITECTURE.md 第 8 节、
// qtvt-poc/README.md。基本管线(渲染/键盘/resize)验证过之后，这一版补齐了
// 标准终端该有的输入(IME/鼠标选区/剪贴板/右键菜单)、视觉(字体/配色/光标)、
// 回滚缓冲区——目标是在 ExperimentalLocalSession 里追平 TerminalSessionBase
// (QTermWidget)那条路径的日常使用体验，见 ~/.claude/plans 里这一轮的计划。
// 仍然没做的：Windows/macOS 后端、Sixel、鼠标上报模式(vim/htop 等全屏应用的
// 终端鼠标追踪)、OSC 52、响铃视觉提示——这些明确在这一轮范围之外。
class TermWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TermWidget(QWidget *parent = nullptr);
    ~TermWidget() override;

    // shellPath 必须是绝对路径(ptyqt 的 UnixPtyProcess::startProcess() 目前
    // 就是这么写的，见 third_party/ptyqt/VENDORED.md)。
    // 本地终端：自己起一个 pty 跑 shellPath。
    // workingDirectory 是 shell 的起始工作目录，为空交给后端默认(家目录)。
    bool start(const QString &shellPath, const QString &workingDirectory = QString());

    // 外部字节流模式：**不建 pty**，数据从外面喂进来、用户敲的键从信号发出去。
    //
    // SSH 会话用这个：libssh 给的就是一条字节流，中间再垫一个本地 pty 纯属
    // 多此一举(现在"spawn ssh 接到本地 pty"那套就是这么绕的)。调用方负责把
    // 收到的字节丢进 feedIncoming()，并接住 outgoingData()/resizeRequested()
    // 转发给对端。
    //
    // 顺带说明为什么不用 QTermWidget 干这件事：它的 startTerminalTeletype()
    // 只实现了出向(用户敲的键送出来)，**入向没有任何公开入口**——没有对应的
    // 槽，内部的 Session/Pty 也全藏在私有的 m_impl 后面。所以外部字节流驱动
    // 的终端只能由这个控件来做。
    void startExternal();
    // 把从对端收到的字节喂给终端解析器。
    void feedIncoming(const QByteArray &data);

    // ── 远程协助（docs/REMOTE_ASSIST.md）用的三个入口 ──────────────────
    //
    // sendInput()：把一段"用户输入字节"交给终端。pty 模式写 pty、外部流模式
    // 发 outgoingData()——keyPressEvent/flushVtermOutput() 走的就是这条。协助方
    // 注入的输入与本人敲键**完全同一个路径**，不需要第二套按键编码逻辑。
    void sendInput(const QByteArray &bytes);
    // setRemoteInput()：协助方注入的输入。与 sendInput() 的区别是**不受本地输入
    // 门控影响**（见 setLocalInputEnabled()）——主人锁住本地输入时，协助方仍然
    // 要能操作。谁该调用它是 AssistHost 的事（只在控制权归协助方时调）。
    void sendRemoteInput(const QByteArray &bytes);
    // 远程协助的互斥控制权：控制权在协助方时把本地输入锁掉（主人敲键不再写进
    // pty/流，也不会被转发出去）。锁住期间本地键鼠看起来"没反应"——界面上必须
    // 有明确提示，不能让主人以为是程序卡了。
    void setLocalInputEnabled(bool enabled);
    bool localInputEnabled() const { return m_localInputEnabled; }
    // setFixedGrid()：把网格固定成对端（主人）的尺寸。设了之后本控件不再按
    // 自己的大小算 cols/rows，两端看的是同一屏（否则同一个字节流在两边换行
    // 位置不同，协助方看到的跟主人不一样）。传 0/0 恢复跟随控件尺寸。
    // 注：v1 不做"控件比网格小时自动缩放"——控件小了就是裁切，请把窗口拉大，
    // 详见设计文档里的待办。
    void setFixedGrid(int cols, int rows);
    // 当前网格尺寸（列/行）。终端共享时它就是两端统一的那份网格。
    int gridColumns() const { return m_cols; }
    int gridRows() const { return m_rows; }

signals:
    // 外部流模式下用户敲的键(已经按终端语义编码成字节)，调用方负责发给对端。
    // pty 模式下不会发这个信号——那时候直接写进 pty 了。
    void outgoingData(const QByteArray &data);
    // 收到对端字节时发一次（pty 输出或 SSH 外部流，两条路都经过 feedIncoming()）。
    // **只给远程协助转发用**：不要在这个槽里改终端状态，它就是个旁路。
    void incomingData(const QByteArray &data);
    // 终端网格尺寸变了，调用方要把新尺寸告诉对端(SSH 是
    // ssh_channel_change_pty_size，远程协助是重发网格尺寸给协助方)。
    // **本地 pty 模式也会发**——协助方渲染用的网格就是从这里拿的；本地 pty
    // 自己的尺寸不靠这个信号，resizeEvent 里直接调了。
    void resizeRequested(int cols, int rows);
    // 远端/本地 shell 上报的当前工作目录（OSC 7 或 systemd 的 OSC 3008）。
    // **这是"跟随 cd"唯一的信息来源**：不解析用户敲的 cd 命令——那样
    // pushd、脚本里的切换、符号链接全都对不上；shell 自己报的才是真的。
    // 远端没配置上报时这个信号永远不发，界面上要如实显示"用不了"，不能假装
    // 在跟随。
    void workingDirectoryChanged(const QString &path);
    // Shell 集成（OSC 133 的 D 标记）：一条命令结束时带上退出码。
    // 解析端只认转义序列，不依赖注入——用户自己的 shell 配置发了也能用；
    // 注入那段脚本见 ssh/shellintegration.h（默认关）。
    void shellCommandFinished(int exitCode);
    // 终端里的可点击链接（Ctrl/Cmd + 单击）。Url 由会话层打开浏览器，
    // File/HostPort 目前复制到剪贴板。
    void linkActivated(const QString &target, int kind);
    // 用户按回车/粘贴带换行、把一条命令提交给 shell 的时刻；用来算命令耗时。
    void commandSubmitted();

public:

    // 调试/自动化测试用——把当前屏幕内容按行导出成纯文本(每行末尾空白裁掉)，
    // 不带颜色/属性信息。用来在没有真人盯着屏幕看的情况下，程序化断言
    // "某段输出真的被正确解析并出现在了正确的位置"。
    QString debugScreenText() const;
    // 在回滚缓冲区 + 当前屏幕里查找 needle，选中并滚到可见位置。
    // forward=false 表示找上一处；同一段 needle 连续调用会依次跳转。
    bool findText(const QString &needle, bool forward);
    // 关掉查找：清空匹配缓存并取消当前匹配的选中高亮。
    void clearSearchSelection();
    // 把当前**可见屏幕**导出成一段等价的 ANSI 字节流(清屏 + 逐行重画 + 定位
    // 光标)，喂给另一个 TermWidget 就能得到同一屏内容。远程协助用它补"协助方
    // 中途加入时的那一屏"：协助方只能在连接之后看到新产生的字节，主人之前
    // 已经打在屏幕上的内容(提示符、"我刚才敲了什么"、那段报错)他看不到——而
    // 那些恰恰是"帮我看下这个报错"里最要紧的部分。
    //
    // 边界，如实说明：
    //   * 颜色写的是**格子里的原始标记**(默认色/调色板索引/RGB)，不是解析后的
    //     RGB——这样协助方用它自己那份配色渲染，跟"协助方本地自己跑同一个
    //     程序"看到的一致；写死 RGB 会让快照里的旧内容与随后流过来的新内容
    //     颜色不一样(同一个提示符一半是主人的绿、一半是协助方的绿)。
    //   * 只带"当前可见屏幕"：主人往上翻回滚缓冲区时看到的历史不会跟过去，
    //     协助方拿到的是**实时屏幕**那一屏。
    //   * 只带备用屏幕开关与光标可见性，**带不了**光标键应用模式、鼠标上报、
    //     bracketed paste 这些"终端模式"——libvterm 没有公开的读接口。后果：
    //     协助方中途加入时若主人正在 vim 里，方向键编码可能对不上(见
    //     docs/REMOTE_ASSIST.md §13)。要彻底解决得重放历史字节流，不在这一版。
    //   * 滚动条位置、选区、鼠标上报模式都不复制。
    QByteArray snapshotAnsi() const;

    // 配色方案的搜索路径（用户目录优先于系统目录），以及枚举出来的可用方案名。
    // 设置页那个下拉框和这里的渲染必须用**同一份**路径定义，否则会出现
    // "下拉框里列得出来、选了却不生效"。原来那个下拉是调
    // QTermWidget::availableColorSchemes() 的，摘掉 QTermWidget 依赖之后
    // 由这里提供。
    //
    // 返回值里**不含**内置的 "TatoTerm"——它是打包进 qrc 的资源，不在磁盘的
    // 方案目录里，调用方自己加。
    static QStringList colorSchemeSearchPaths();
    static QStringList availableColorSchemes();

signals:
    // shell 进程退出时发——ptyqt 的 notifier() 返回的其实就是内部那个
    // QProcess(见 third_party/ptyqt/unixptyprocess.h 的 ShellProcess)，这里
    // 转发它的 finished 信号，调用方(比如 SessionView 的具体实现)不需要
    // 知道 IPtyProcess 内部细节。
    void finished();
    // shell 通过 OSC 转义序列(比如 `printf '\033]0;标题\007'`)改标题时发——
    // 见 cbSettermprop() 里 VTERM_PROP_TITLE 分支的注释。
    void titleChanged(const QString &title);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    QSize sizeHint() const override;
    // 不让 Qt 用 Tab/⇧Tab 做焦点遍历——QWidget::event() 默认在 keyPressEvent()
    // 之前就用 Tab/Backtab 触发 focusNextPrevChild()，一旦它返回 true 这个按键
    // 直接被吞掉，根本轮不到 keyPressEvent()(终端里 Tab 是命令补全，不该被
    // 当成 UI 焦点切换)，见 .cpp 里的实现注释。
    bool focusNextPrevChild(bool next) override;

public:
    // 右键菜单/快捷键复制粘贴用，ExperimentalLocalSession 那边也要判断"有没有
    // 选区"来决定"复制"菜单项是否可点——见 TerminalSessionBase::showContextMenu()
    // 同样的用法。
    bool hasSelection() const { return m_hasSelection; }
    QString selectedText() const;
    // 自动化测试用：取"视图坐标 a..b(含两端)"这段区间会复制出来的文本，
    // selectedText() 就是拿当前选区调它——自动换行出来的那些行之间不该有换行，
    // 这条行为只能靠程序断言(肉眼看着"两行"，按 Home 又回到行首，很容易误判)。
    QString debugSelectionText(VTermPos a, VTermPos b) const;
    void copySelection();
    void pasteFromClipboard();
    // AI 助手用：把一段文本写进终端输入行，**不回车**——只插入，执行与否
    // 由用户按 Enter 决定。只取第一行：多行内容在不支持 bracketed paste 的
    // shell 里会被逐行执行，风险太大。
    void insertText(const QString &text);

private slots:
    void onPtyReadyRead();
    void handleScrollBarValueChanged(int value);
    void toggleCursorBlink();

private:
    void recalcGrid();
    void initVterm(); // vterm/screen 的创建和回调注册，两种模式共用
    void flushVtermOutput(); // 把 vterm_output_read() 攒出来的字节写回 pty
    // 粘贴的实际实现（尾随换行裁剪、多行确认、bracketed paste）。剪贴板粘贴
    // 和中键粘贴主选区共用这一份，两者只是取文本的来源不同。
    void pasteText(QString text);
    // 把当前选区写进 X11/Wayland 的主选区(PRIMARY)，供中键粘贴使用。
    void updatePrimarySelection();
    void applyColorScheme();
    void computeFontVariants();
    VTermPos posFromPixel(const QPoint &p) const;
    // 取一行"当前视图"里的纯文本(不带颜色/属性)，用于双击选词时判断词边界；
    // 只取实时屏幕那一行(回滚缓冲区里的历史行不支持双击选词，用户拖动选取
    // 依然能选中，只是双击这个便利手势缩小到当前视口内)。
    QString rowPlainText(int row) const;
    // 这一视图行是不是"上一行自动换行接过来的"（libvterm 的 lineinfo.continuation）。
    // 复制选区时靠它决定行间要不要写换行：一条被换行显示的逻辑行，复制出去必须
    // 还是一条（否则粘回去就多出一个真换行，shell 直接执行掉前半句）。
    bool isRowContinuation(int viewRow) const;
    // 统一的"取某个视图行(考虑了回滚偏移量)第 col 格"入口，paintEvent()/
    // debugScreenText() 都改用这个而不是直接调 vterm_screen_get_cell()——
    // m_scrollOffset==0 时两者等价，>0 时从 m_scrollback 里取。见 Phase 3
    // 的实现注释。
    bool getCellAt(int viewRow, int col, VTermScreenCell &out) const;
    // 只把光标所在那一格标脏，而不是无脑 update() 整个 widget——见实现处的
    // 注释，这是性能关键：光标每移动一次就全量重绘的话，大段输出时精确脏
    // 矩形的优化会被彻底抵消。
    QRect cursorCellRect(const VTermPos &pos) const;
    void updateCursorCell(const VTermPos &pos);
    // 把一块脏矩形攒起来、延迟刷新，而不是立刻 update()——见实现处的注释，
    // 这是"读 pty"和"刷屏"解耦的关键，直接决定 shell 端 write() 会不会被
    // 渲染拖住。
    void scheduleDamage(const QRect &rect);
    void flushDamage();
    void scrollToBottom();
    // 回滚缓冲区滚动(Shift+PageUp/PageDown/Up/Down)，正数往上翻。
    void scrollByLines(int lines);
    void updateScrollBarRange();

    // libvterm 回调(C 函数指针，`user` 传 this)
    static int cbDamage(VTermRect rect, void *user);
    static int cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void *user);
    static int cbSettermprop(VTermProp prop, VTermValue *val, void *user);
    static int cbBell(void *user);
    // OSC 7 / OSC 3008 —— libvterm 不认识这两个，从 unrecognised fallback 接。
    static int cbOsc(int command, VTermStringFragment frag, void *user);
    static int cbSbPopline(int cols, VTermScreenCell *cells, void *user);
    // 带 continuation 标志的推入回调（旧版 sb_pushline 没有这个信息）。
    static int cbSbPushline4(int cols, const VTermScreenCell *cells, bool continuation, void *user);

    IPtyProcess *m_pty = nullptr;
    // true = 外部字节流模式(没有 m_pty)，见 startExternal() 的注释。
    bool m_externalMode = false;
    VTerm *m_vterm = nullptr;
    VTermScreen *m_vtermScreen = nullptr;
    // vterm_obtain_state() 拿到的就是 screen 内部在用的那个 state，用来查每一行
    // 的 lineinfo(自动换行标记)。没有公开接口能从 screen 反查 state，只能自己留着。
    VTermState *m_vtermState = nullptr;

    QFont m_font;
    // 粗体/斜体的字体变体——预先算好、缓存住，不是每次画一个 run 才临时
    // construct，见 computeFontVariants() 的实现注释(核心是校准
    // letterSpacing，不只是为了省一次 QFont 构造的开销)。
    QFont m_fontBold;
    QFont m_fontItalic;
    QFont m_fontBoldItalic;
    int m_cellWidth = 1;
    int m_cellHeight = 1;
    int m_cellAscent = 1;
    int m_cols = 80;
    int m_rows = 24;
    // 远程协助：对端（主人）的网格尺寸。非 0 时 recalcGrid() 固定用这两个值，
    // 不再按本控件大小算（见 setFixedGrid() 的说明）。0 = 跟随控件尺寸。
    int m_fixedCols = 0;
    int m_fixedRows = 0;
    // 本地输入是否放行。只有远程协助把控制权交给对方时才会置 false。
    bool m_localInputEnabled = true;
    // sendInput()/sendRemoteInput() 共同的落点。
    void writeToTarget(const QByteArray &bytes);

    // applyColorScheme() 里设成配色方案的默认背景/前景色——paintEvent() 用
    // 来填充网格没有正好整除窗口尺寸时留下的边角空隙，以及判断要不要跳过
    // 一段"背景色等于默认色"的 fillRect()，见两处用到的地方的注释。这里给
    // 的初值就是配色方案的默认值(不是 Qt::black)，万一 paintEvent() 在
    // applyColorScheme() 真正跑之前被调用(理论上不会，start() 里顺序已经
    // 保证)，也不会露出一块跟主题不搭的纯黑。
    QColor m_defaultBg{29, 45, 61};
    QColor m_defaultFg{242, 242, 243};
    // "粗体 + 没有显式换色的默认前景"要换成这个——配色方案的
    // [ForegroundIntense] 变体，见 termwidget.cpp toQColor() 的注释。
    QColor m_defaultFgIntense{255, 255, 255};

    VTermPos m_cursorPos{0, 0};
    bool m_cursorVisible = true;
    // 是否处于备用屏幕(vim/less/htop 这类全屏应用会切过去)——Shift+PageUp
    // 这类回滚快捷键只在非备用屏幕下由我们自己拦截处理，备用屏幕下要原样
    // 转发给应用，跟真实终端的 keytab 里 `-AppScreen` 那个条件一致(见
    // design/sources/qtermwidget-2.1.0/lib/ExtendedDefaultTranslator.h)。
    bool m_altScreen = false;

    // OSC 标题转义序列可能分片到达，见 cbSettermprop() VTERM_PROP_TITLE
    // 分支的注释——跨分片拼接用，final 分片到达才真正 emit titleChanged()。
    QString m_pendingTitle;
    // OSC 载荷的跨分片缓冲（跟 m_pendingTitle 同理）。
    QString m_pendingOsc;
    QString m_workingDirectory;


    // 光标闪烁——terminal/cursorBlink 设置项，见构造函数里的读取和
    // toggleCursorBlink() 的注释。
    QTimer *m_cursorBlinkTimer = nullptr;
    // 输出刷新节流——攒着的脏区域 + 两个定时器，键位照抄真实终端的
    // Emulation::bufferedUpdate()(见 design/sources/qtermwidget-2.1.0/
    // lib/Emulation.cpp)：timer1 每来新数据就重置(输出停下来才刷)，timer2
    // 只在没跑时启动、不重置(保证输出再密集也有个刷新上限)。
    // 用外接矩形而不是 QRegion 累加——QRegion 的 += 每次都要做矩形合并/
    // 规范化，脏矩形成千上万地攒进来时这本身就成了热点(实测占 67ms)；终端
    // 的脏区域基本都是连续的若干行，外接矩形跟真实脏区域差不了多少，而
    // united() 是 O(1)。多画的那点区域远比 QRegion 的合并开销便宜。
    QRect m_pendingDamage;
    QTimer *m_flushTimer1 = nullptr;
    QTimer *m_flushTimer2 = nullptr;

    bool m_cursorBlinkOn = true;

    // 光标形状——terminal/cursorShape 设置项("block"/"bar"/"underline")，跟
    // TerminalSessionBase::settingsTerminalCursorShape() 是同一个设置项，但
    // 这里不复用它返回的 QTermWidget 专属枚举，自己存一个中性的字符串标记，
    // 三选一直接在 paintEvent() 里判断，逻辑很薄不值得为此抽共享类型。
    QString m_cursorShape = QStringLiteral("block");

    // 输入法组字预览——inputMethodEvent() 写，paintEvent() 读，光标位置画一段
    // 带下划线的预览文字，见头文件 inputMethodEvent() 声明处的注释。
    QString m_preeditText;

    // 鼠标选区：格子坐标，m_selStart/m_selEnd 不保证 start 在 end 前面(要看
    // 用户从哪个方向拖)，用的地方统一用 vterm_pos_cmp() 排一下序。
    bool m_selecting = false;
    bool m_hasSelection = false;
    VTermPos m_selStart{0, 0};
    VTermPos m_selEnd{0, 0};
    bool m_copyOnSelect = false;

    // 三击选行——Qt 没有原生的"三击"事件，自己用间隔计时器在 mousePressEvent()
    // 里判连续点击次数(超过一定间隔或者换了格子就重新计数)，1=按字符选区，
    // 2=选词，3=选行，见 .cpp 里 mousePressEvent() 的注释。
    QElapsedTimer m_clickTimer;
    int m_clickCount = 0;
    VTermPos m_lastClickPos{-1, -1};

    // 回滚缓冲区——sb_pushline()/sb_popline() 回调把滚出屏幕的整行搬进/搬出
    // 这个环形缓冲区，见头文件 getCellAt() 声明处和 .cpp 里对应实现的注释。
    // 用 std::deque 而不是 QList——裁掉超出上限的最老行是 pop_front()，容量
    // 上万行时 QList::removeFirst() 每次都要整体搬移(Qt6 里 QList 是数组
    // 实现)，deque 的头部弹出是真正 O(1)，大量输出滚屏时不会退化成 O(n²)。
    // 回滚行连同它的"自动换行接续"标记一起存：选区跨到历史行时，这个标记同样
    // 决定行间要不要写换行。
    struct ScrollbackLine
    {
        QVector<VTermScreenCell> cells;
        bool continuation = false;
    };
    // 终端内查找（Ctrl+F）的状态。
    QString m_searchNeedle;
    QVector<QPair<int, int>> m_searchMatches; // (全局行号, 列)
    int m_searchIndex = -1;
    // 当前选区是不是"搜索高亮"（而不是用户拖出来的选区）。只有它会在内容
    // 变化/resize 时被自动清掉。
    bool m_searchSelectionActive = false;

    // 鼠标下方识别到的链接。kind: 0=url, 1=host:port, 2=file:line。
    struct HoveredLink
    {
        bool valid = false;
        int row = -1;
        int startCol = -1;
        int endCol = -1;
        QString text;
        int kind = 0;
    };
    HoveredLink m_hoveredLink;
    void updateHoveredLink(const QPoint &pos);
    void clearHoveredLink();
    QString viewRowPlainText(int row, QVector<int> *charToCell) const;
    QString linePlainTextAt(int globalLine, QVector<int> *charToCell) const;

    std::deque<ScrollbackLine> m_scrollback;
    int m_scrollbackMaxLines = 10000;
    int m_scrollOffset = 0; // 0=停在最新输出，>0=往上翻了多少行
    QScrollBar *m_scrollBar = nullptr;
    bool m_updatingScrollBar = false; // 防止 setRange()/setValue() 触发的信号又反过来改 m_scrollOffset
};
