#include "terminal/experimental/termwidget.h"
#include "style/theme.h"

#include "terminal/experimental/ptyqt/iptyprocess.h"
#include "terminal/experimental/ptyqt/ptyqt.h"

#include "app/shortcutregistry.h"
#include "terminal/terminalfontsettings.h"

#include <QClipboard>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <utility>

namespace
{
// libvterm 内部对"宽字符(比如 CJK，占 2 个终端格子)"的表示方式：宽字符本身
// 的 codepoint 存在它左边那一格，紧跟着的右边那一格(continuation cell)的
// chars[0] 被塞进一个哨兵值 (uint32_t)-1(0xFFFFFFFF，不是合法 Unicode
// 码点)——vterm_screen_get_cell() 靠"下一格是不是这个哨兵值"反推当前格的
// cell.width 是 1 还是 2(见 libvterm screen.c 里 vterm_screen_get_cell()
// 的实现)。第一版没处理这个：把 (uint32_t)-1 原样丢给
// QString::fromUcs4()，画出来的是 Qt 对"无法解码的码头"的兜底替换字形，
// 这正是实测中文字符旁边多出来的那个乱码方块的根因(截图/程序化断言都能
// 复现)，不是取色或者 pty 管线的问题。
constexpr uint32_t kWideCharContinuation = static_cast<uint32_t>(-1);

bool isContinuationCell(const VTermScreenCell &cell)
{
    return cell.chars[0] == kWideCharContinuation;
}

// VTermScreenCell::chars 是 UTF-32 codepoint 数组，最多
// VTERM_MAX_CHARS_PER_CELL 个(基础字符 + 组合字符)，0 结尾。这一版只取
// 第一个字符渲染，组合字符(变音符号那一类)暂不处理——够验证基本管线。
// 调用方必须先用 isContinuationCell() 排除掉宽字符的第二格，否则会把哨兵值
// 当成正常码点传给 fromUcs4()。
QString cellText(const VTermScreenCell &cell)
{
    if (cell.chars[0] == 0)
        return QStringLiteral(" ");
    return QString::fromUcs4(reinterpret_cast<const char32_t *>(cell.chars), 1);
}

QColor toQColor(VTermScreenCell cell, const VTermScreen *screen, bool foreground, const QColor &defaultFgIntense)
{
    // reverse video(常见于 shell 提示符分段、less/man 高亮、状态栏这类场景，
    // SGR 7 = ESC[7m)——libvterm 只在 cell.attrs.reverse 标出这个属性，颜色
    // 本身不会预先对调(见 libvterm state.c 里 vterm_screen_get_cell() 的
    // 实现，pen.fg/pen.bg 原样复制，reverse 只是个标志位)，前景背景对调是
    // 渲染端自己的责任，之前完全没处理——很多提示符主题、less/man 的高亮都
    // 靠这个而不是显式换色，之前这些地方全部颜色不对(前景背景没换，看起来
    // 要么看不清要么颜色错位)，这正是"配色不正常"里除了默认色之外的另一块
    // 根因。
    bool wantForeground = foreground;
    if (cell.attrs.reverse)
        wantForeground = !wantForeground;
    VTermColor col = wantForeground ? cell.fg : cell.bg;
    // "粗体 + 未显式换色的默认前景"要换成配色方案的 XxxIntense 变体——见
    // assets/colorschemes/TatoTerm.colorscheme 里 [Foreground]/
    // [ForegroundIntense] 是两个独立小节这件事本身：这不是巧合，是 KDE/
    // Konsole 这套 .colorscheme 格式的既定约定，QTermWidget 正是这么处理
    // 粗体默认色文字的。之前只处理了"粗体 + 显式指定 0-7 号 ANSI 色"这种
    // 情况(靠 vterm_state_set_bold_highbright()，见 applyColorScheme())，
    // 漏了"没显式换色、纯粹靠默认前景 + 粗体"这种更常见的情况(比如 ls
    // 列出的普通文件名——很多 LS_COLORS 配置里目录/可执行文件之类才有专门
    // 颜色，普通文件就是"默认色 + 不加粗"或者某些配置下"默认色 + 加粗")，
    // 实测比对过真实 QTermWidget 的截图，同样的粗体默认色文字它明显更亮，
    // 就是这个原因——VTERM_COLOR_IS_DEFAULT_FG 这个检查必须在
    // vterm_screen_convert_color_to_rgb() 之前做，那个函数会把标记位清掉。
    if (wantForeground && cell.attrs.bold && VTERM_COLOR_IS_DEFAULT_FG(&col))
        return defaultFgIntense;
    vterm_screen_convert_color_to_rgb(screen, &col);
    return QColor(col.rgb.red, col.rgb.green, col.rgb.blue);
}

// ── snapshotAnsi() 用的 SGR 拼装（见 termwidget.h 里那个方法的说明）──────────
//
// 一个格子的颜色 → SGR 的参数片段（带前导分号）；默认色返回空——每条 SGR 都以
// `\x1b[0` 开头统一归零过了，默认色不需要再显式写 39/49。
QByteArray colorSgrParams(const VTermColor &col, bool foreground)
{
    if (foreground) {
        if (VTERM_COLOR_IS_DEFAULT_FG(&col))
            return QByteArray();
    } else if (VTERM_COLOR_IS_DEFAULT_BG(&col)) {
        return QByteArray();
    }
    if (VTERM_COLOR_IS_INDEXED(&col)) {
        const int idx = col.indexed.idx;
        // 0-7 → 30-37/40-47，8-15 → 90-97/100-107，其余(256 色/真彩调色板)
        // 走 38;5;n。**写索引不写 RGB**，理由见 snapshotAnsi() 的注释。
        if (idx < 8)
            return QByteArray(";") + QByteArray::number((foreground ? 30 : 40) + idx);
        if (idx < 16)
            return QByteArray(";") + QByteArray::number((foreground ? 90 : 100) + idx - 8);
        return QByteArray(foreground ? ";38;5;" : ";48;5;") + QByteArray::number(idx);
    }
    QByteArray out(foreground ? ";38;2;" : ";48;2;");
    out += QByteArray::number(static_cast<int>(col.rgb.red));
    out += ';';
    out += QByteArray::number(static_cast<int>(col.rgb.green));
    out += ';';
    out += QByteArray::number(static_cast<int>(col.rgb.blue));
    return out;
}

// 一个格子完整的样子 → 一条 SGR（以 `\x1b[0` 开头，即先归零再设置）。快照那边
// 是"样式跟上一个格子不同才写一条"，所以这里不吝惜字节：每条自己带归零，不会
// 出现"上一条的属性漏进这一段"这种要靠推演才能确认的事。
//
// 只写渲染器真的会画的那几项：粗体/斜体/反显/前景背景色。下划线、删除线、闪烁、
// 隐藏 paintEvent() 都不画——快照里照带会让协助方看到比主人**多**的东西，反而
// 变成"你那边有下划线？我这儿没有啊"这种对不上的对话。渲染器哪天开始画了，
// 这里补上即可（两个地方必须一起改）。
QByteArray cellSgr(const VTermScreenCell &cell)
{
    QByteArray sgr = "\x1b[0";
    if (cell.attrs.bold)
        sgr += ";1";
    if (cell.attrs.italic)
        sgr += ";3";
    if (cell.attrs.reverse)
        sgr += ";7";
    sgr += colorSgrParams(cell.fg, true);
    sgr += colorSgrParams(cell.bg, false);
    sgr += 'm';
    return sgr;
}

// 这个格子在快照里要不要画出来。空格只有在"背景不是默认色"或"反显"时才算内容
// ——vim/htop 的状态栏、ls 的整行高亮、选中一行都靠背景色铺满，把这种空格当
// 空白裁掉会直接丢掉一整条状态栏。
bool cellHasVisibleContent(const VTermScreenCell &cell)
{
    if (isContinuationCell(cell))
        return false; // 宽字符的第二格，由它左边那一格代表（宽一格，占两格）
    if (cell.chars[0] != 0 && cell.chars[0] != static_cast<uint32_t>(' '))
        return true;
    return !VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) || cell.attrs.reverse;
}

// 竖直滚动条固定宽度——只是个视觉细节，不需要为它单独加设置项。
constexpr int kScrollBarWidth = 14;

// 文字区域四周留的边距——照抄真实 QTermWidget 的默认值(见
// design/sources/qtermwidget-2.1.0/lib/TerminalDisplay.cpp 里
// `_leftBaseMargin(1)`/`_topBaseMargin(1)`，内容宽度按
// `width() - 2 * _leftBaseMargin` 算，也就是左右/上下各留 1px)。之前没有这个
// 边距，文字直接贴着窗口边缘画，跟真实终端并排一比就看出来了。
constexpr int kTextMargin = 1;

// 从一份 QTermWidget 同款格式的 .colorscheme INI 文件里读一个"R,G,B"字段
// (比如 [Background] 节的 Color=29,45,61)，解析失败(字段不存在/格式不对)就
// 返回 fallback，不让一个格式有问题的方案文件整个渲染崩掉，只是那一项颜色
// 没换成功。注意：QSettings 的 IniFormat 会把没加引号的逗号分隔值自动解析成
// QStringList(不是字面字符串"29,45,61")，实测验证过——直接
// value(...).toString() 对这种值永远拿到空字符串，必须先 toStringList()
// 再逐个转 int，不能想当然地当普通字符串 split(',')。
QColor iniColor(const QSettings &ini, const QString &group, const QColor &fallback)
{
    const QStringList parts = ini.value(group + QStringLiteral("/Color")).toStringList();
    if (parts.size() != 3)
        return fallback;
    bool okR = false;
    bool okG = false;
    bool okB = false;
    const int r = parts.at(0).trimmed().toInt(&okR);
    const int g = parts.at(1).trimmed().toInt(&okG);
    const int b = parts.at(2).trimmed().toInt(&okB);
    if (!okR || !okG || !okB)
        return fallback;
    return QColor(r, g, b);
}
} // namespace

TermWidget::TermWidget(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAccessibleName(tr("终端"));
    setAccessibleDescription(tr("终端输出区域，可输入命令；按 Ctrl+F 搜索，Tab 切换焦点。"));
    // IME(中文/日文等输入法)支持的前提——没有这个属性，Qt 不会给这个 widget
    // 建立输入法上下文，inputMethodEvent()/inputMethodQuery() 根本收不到
    // 调用，fcitx5/ibus 的切换热键、组字预览全都不会工作(实测复现过：Ctrl+
    // Space 在这个 widget 有焦点时完全没反应)。
    setAttribute(Qt::WA_InputMethodEnabled, true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::IBeamCursor);
    setMouseTracking(true); // 链接悬停需要没有按键时的鼠标移动

    m_font = settingsTerminalFont();
    QFontMetrics fm(m_font);
    m_cellWidth = fm.horizontalAdvance(QLatin1Char('M'));
    m_cellHeight = fm.height();
    m_cellAscent = fm.ascent();
    computeFontVariants();

    QSettings settings;
    m_cursorShape = settings.value(QStringLiteral("terminal/cursorShape"), QStringLiteral("block")).toString();
    m_copyOnSelect = settings.value(QStringLiteral("terminal/copyOnSelect"), false).toBool();
    m_scrollbackMaxLines = settings.value(QStringLiteral("terminal/scrollbackLines"), 10000).toInt();
    if (settings.value(QStringLiteral("terminal/cursorBlink"), false).toBool()) {
        m_cursorBlinkTimer = new QTimer(this);
        m_cursorBlinkTimer->setInterval(530); // 跟大多数终端默认闪烁间隔接近
        connect(m_cursorBlinkTimer, &QTimer::timeout, this, &TermWidget::toggleCursorBlink);
        m_cursorBlinkTimer->start();
    }

    // 输出刷新节流的两个定时器，见 scheduleDamage() 的注释。
    m_flushTimer1 = new QTimer(this);
    m_flushTimer1->setSingleShot(true);
    connect(m_flushTimer1, &QTimer::timeout, this, &TermWidget::flushDamage);
    m_flushTimer2 = new QTimer(this);
    m_flushTimer2->setSingleShot(true);
    connect(m_flushTimer2, &QTimer::timeout, this, &TermWidget::flushDamage);

    m_scrollBar = new QScrollBar(Qt::Vertical, this);
    m_scrollBar->setRange(0, 0);
    connect(m_scrollBar, &QScrollBar::valueChanged, this, &TermWidget::handleScrollBarValueChanged);
}

TermWidget::~TermWidget()
{
    if (m_pty) {
        m_pty->kill();
        delete m_pty;
    }
    if (m_vterm)
        vterm_free(m_vterm);
}

void TermWidget::initVterm()
{
    recalcGrid();

    m_vterm = vterm_new(m_rows, m_cols);
    vterm_set_utf8(m_vterm, 1);
    m_vtermScreen = vterm_obtain_screen(m_vterm);
    // 跟 screen 内部是同一个 state（vterm_obtain_state() 只在第一次建），
    // 拿它查 lineinfo.continuation，见 isRowContinuation()。
    m_vtermState = vterm_obtain_state(m_vterm);
    vterm_screen_enable_altscreen(m_vtermScreen, 1);
    applyColorScheme();

    static const VTermScreenCallbacks callbacks = {
        &TermWidget::cbDamage,
        nullptr, // moverect——v1 不做局部搬移优化，交给 damage 整体重绘
        &TermWidget::cbMoveCursor,
        &TermWidget::cbSettermprop,
        &TermWidget::cbBell,
        nullptr, // resize——resize 是我们主动发起的(resizeEvent里调 vterm_set_size)，不需要反向回调
        nullptr, // sb_pushline——被下面的 sb_pushline4 取代：旧接口拿不到
                 // "这一行是不是自动换行接上来的"，而复制选区需要它。
        &TermWidget::cbSbPopline,
        nullptr, // sb_clear——回滚缓冲区被应用主动清空时的回调，不处理：缓冲区
                 // 里残留的旧内容继续可以往回滚，只是理论上"clear"之后应该
                 // 连回滚一起清掉，这轮先不做，接受这个简化。
        &TermWidget::cbSbPushline4,
    };
    // 让 libvterm 自己先把 damage 合并成整行再报给我们，而不是逐格报告。
    // 默认档位是 VTERM_DAMAGE_CELL(每个格子一次回调)，实测跑一次 `history`
    // (50KB 输出)光 cbDamage/cbMoveCursor 就被调了 5 万多次，光累加脏区域
    // 就吃掉 67ms，还把解析整体拖到 236ms——而这些回调最后合并出来的也就
    // 几十个矩形，绝大部分调用都是白做的。换成 ROW 档之后回调次数直接降到
    // 跟行数一个量级。
    vterm_screen_set_damage_merge(m_vtermScreen, VTERM_DAMAGE_ROW);

    vterm_screen_set_callbacks(m_vtermScreen, &callbacks, this);
    // 声明"这个回调结构体是带 sb_pushline4 的新 ABI"，libvterm 才会走它。
    vterm_screen_callbacks_has_pushline4(m_vtermScreen);

    // libvterm 自己认识的 OSC 只有 0/1/2(标题)、10-12(颜色查询)、52(剪贴板)
    // 那几个；OSC 7 和 OSC 3008 属于"不认识"，只能从 unrecognised fallback
    // 里接。这是"跟随 cd"唯一的信息来源——远端 shell 主动上报自己的工作目录。
    // 设计稿里写的"读 /proc/<pid>/cwd"那个办法在 SSH 会话上根本不成立：本地
    // 没有那个进程。
    static const VTermStateFallbacks fallbacks = {
        nullptr, // control
        nullptr, // csi
        &TermWidget::cbOsc,
        nullptr, // dcs
        nullptr, // apc
        nullptr, // pm
        nullptr, // sos
    };
    vterm_state_set_unrecognised_fallbacks(vterm_obtain_state(m_vterm), &fallbacks, this);

    vterm_screen_reset(m_vtermScreen, 1);

}

void TermWidget::startExternal()
{
    m_externalMode = true;
    initVterm();
    // 立刻把当前网格尺寸告诉调用方——对端(比如 SSH 的 pty)得按这个尺寸开，
    // 不然第一屏的换行位置就是错的。
    emit resizeRequested(m_cols, m_rows);
}

void TermWidget::feedIncoming(const QByteArray &data)
{
    if (m_vterm == nullptr || data.isEmpty())
        return;
    // 搜索高亮的位置是按"当时的行/列"记的；终端内容一变（shell 回显、命令
    // 输出、滚动）高亮区就对到别的内容上了。任何新输出进来都先把搜索高亮
    // 清掉；用户自己拖出来的选区不受影响。
    if (m_searchSelectionActive)
        clearSearchSelection();
    clearHoveredLink();
    // 先旁路发一份给远程协助（如果有）；放在 vterm_input_write 之前，保证转发
    // 的就是"原样收到的字节"，不受解析副作用影响。
    emit incomingData(data);
    vterm_input_write(m_vterm, data.constData(), static_cast<size_t>(data.size()));
}

bool TermWidget::start(const QString &shellPath, const QString &workingDirectory)
{
    initVterm();

    m_pty = PtyQt::createPtyProcess(IPtyProcess::UnixPty);
    QStringList env = QProcessEnvironment::systemEnvironment().toStringList();
    // 见 ptyqt/unixptyprocess.cpp startProcess() 里"变量名不存在就用硬编码
    // 默认值"那段逻辑：默认值里 LC_CTYPE=UTF-8 不是合法 locale 名字(应该是
    // "zh_CN.UTF-8"这种格式)，Linux 上 LANG 单独导出、LC_CTYPE 不单独导出是
    // 正常写法，但会导致这条坏默认值被触发，bash 启动时打印 setlocale 警告
    // (实测复现过)。提前显式导出 LC_CTYPE 跟 LANG 一致的值挡住这条坏默认值。
    //
    // 这里最初还顺手设置了 LC_ALL，是过度修复：LC_ALL 会无条件覆盖包括
    // LC_TIME/LC_COLLATE 在内的所有 locale 子类别，不管用户系统对这些类别
    // 有没有单独配置——实测复现过一个真实后果：同一份 `ls -l` 输出，日期
    // 字段"月"/"年"前后的空格格式在体验版和真实终端(TerminalSessionBase
    // 完全不碰环境变量，保留用户系统原本的 locale 配置)两边不一样，就是
    // 这个 LC_ALL 覆盖把用户系统本来的 LC_TIME 独立设置(如果有的话)给
    // 强制统一成了 LANG 的值。改成显式导出一个空的 LC_ALL——POSIX 语义下
    // 空字符串等同于"没设置"，LC_TIME 等其它类别继续吃用户系统自己的独立
    // 配置；同时因为"LC_ALL"这个变量名已经出现在环境列表里，也顺带挡住了
    // ptyqt 那条"变量名不存在就注入 LC_ALL=en_US.UTF-8"的默认值逻辑(那条
    // 默认值格式本身合法、不会触发 setlocale 警告，但会有同样的覆盖问题)。
    const QString lang = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LANG"));
    if (!lang.isEmpty())
        env.append(QStringLiteral("LC_CTYPE=%1").arg(lang));
    env.append(QStringLiteral("LC_ALL="));
    if (!m_pty->startProcess(shellPath, env, static_cast<qint16>(m_cols), static_cast<qint16>(m_rows),
                             workingDirectory)) {
        qWarning() << "TermWidget::start failed:" << m_pty->lastError();
        return false;
    }
    connect(m_pty->notifier(), &QIODevice::readyRead, this, &TermWidget::onPtyReadyRead);
    // "shell 退出了"这件事，两个 pty 后端暴露的方式不一样——IPtyProcess 接口
    // 本身没有"进程退出"这个概念，两边都是从各自的 notifier() 上取的。
#ifdef Q_OS_WIN
    // ConPTY：notifier() 是 ptyqt 内部的 PtyBuffer(纯 QIODevice，**不是**
    // QProcess——ConPTY 根本没有 QProcess 参与)，所以下面那个 qobject_cast
    // 在这里永远是 nullptr。子进程退出后 ConPTY 的读管道断开，读线程据此发
    // readChannelFinished，那才是 Windows 上对应的信号。
    connect(m_pty->notifier(), &QIODevice::readChannelFinished, this, &TermWidget::finished);
#else
    // Unix：notifier() 返回的 QIODevice* 运行时其实是 ptyqt 内部的 QProcess
    // 子类(ptyqt/unixptyprocess.h 里的 ShellProcess)，qobject_cast 拿到它才能
    // 接 finished 信号，是从它内部实现细节里"偷"出来的。
    if (auto *proc = qobject_cast<QProcess *>(m_pty->notifier())) {
        connect(proc, &QProcess::finished, this, &TermWidget::finished);
    }
#endif
    return true;
}

QStringList TermWidget::colorSchemeSearchPaths()
{
    // 沿用 QTermWidget/Konsole 的既定约定：用户目录优先于系统目录。目录名
    // 仍然是 qtermwidget6 —— 系统包(/usr/share/qtermwidget6/color-schemes/)
    // 里那批现成方案就装在这儿，换个自己的目录名等于把它们全丢掉。
    return {
        QDir::homePath() + QStringLiteral("/.local/share/qtermwidget6/color-schemes"),
        QStringLiteral("/usr/share/qtermwidget6/color-schemes"),
    };
}

QStringList TermWidget::availableColorSchemes()
{
    QStringList names;
    for (const QString &dirPath : colorSchemeSearchPaths()) {
        QDir dir(dirPath);
        if (!dir.exists())
            continue;
        for (const QFileInfo &info :
             dir.entryInfoList(QStringList{QStringLiteral("*.colorscheme")}, QDir::Files, QDir::Name)) {
            // 用户目录里的同名方案覆盖系统目录的，跟上面搜索顺序一致，所以
            // 先出现的赢、后面重名的跳过。
            if (!names.contains(info.completeBaseName()))
                names << info.completeBaseName();
        }
    }
    return names;
}

void TermWidget::applyColorScheme()
{
    if (!m_vterm)
        return;
    VTermState *state = vterm_obtain_state(m_vterm);

    // 内置默认值——assets/colorschemes/TatoTerm.colorscheme 的固定 RGB
    // 值，索引 0-7 对应 ColorN，8-15 对应 ColorNIntense。
    QColor palette[16] = {
        QColor(29, 45, 61),    QColor(201, 120, 120), QColor(148, 188, 227), QColor(214, 196, 150),
        QColor(116, 157, 196), QColor(160, 150, 196), QColor(134, 186, 196), QColor(214, 235, 255),
        QColor(65, 97, 128),   QColor(224, 150, 150), QColor(181, 217, 253), QColor(235, 220, 180),
        QColor(148, 188, 227), QColor(190, 182, 224), QColor(170, 214, 224), QColor(242, 242, 243),
    };
    QColor fg(242, 242, 243);
    QColor bg(29, 45, 61);
    QColor fgIntense(255, 255, 255);

    // 用户在设置页"终端 · 终端配色"选了别的方案——跟
    // TerminalSessionBase::settingsTerminalColorScheme() 读的是同一个
    // terminal/colorScheme 设置项(见 terminalsessionbase.cpp)，之前这里完全
    // 没读过这个设置、永远用上面的内置默认值，这正是实测"设置页配色不生效、
    // 一直是默认配色"的根因。留空或者显式选了内置的"TatoTerm"时维持上面的
    // 默认值不变，跟 settingsTerminalColorScheme() 那边"留空/选 TatoTerm 都
    // 走内置资源"的语义一致；否则按 QTermWidget/Konsole 的搜索路径约定(用户
    // 目录优先于系统目录)去找同名 .colorscheme 文件——这几个系统自带的方案
    // 文件字段结构跟 TatoTerm.colorscheme 完全一样(实测比对过
    // /usr/share/qtermwidget6/color-schemes/ 下的文件)，用 QSettings 当通用
    // INI 读即可，不需要专门的解析器。找不到文件(比如用户手动删过、或者
    // QTermWidget 内部还有这里没覆盖到的搜索路径)就留着内置默认值，不静默
    // 崩成一片黑。
    QSettings settings;
    const QString schemeName =
        settings.value(QStringLiteral("terminal/colorScheme"), QStringLiteral("TatoTerm")).toString();
    if (!schemeName.isEmpty() && schemeName != QStringLiteral("TatoTerm")) {
        QStringList candidates;
        for (const QString &dirPath : colorSchemeSearchPaths())
            candidates << dirPath + QStringLiteral("/%1.colorscheme").arg(schemeName);
        for (const QString &path : candidates) {
            if (!QFile::exists(path))
                continue;
            const QSettings ini(path, QSettings::IniFormat);
            bg = iniColor(ini, QStringLiteral("Background"), bg);
            fg = iniColor(ini, QStringLiteral("Foreground"), fg);
            fgIntense = iniColor(ini, QStringLiteral("ForegroundIntense"), fgIntense);
            for (int i = 0; i < 8; ++i) {
                palette[i] = iniColor(ini, QStringLiteral("Color%1").arg(i), palette[i]);
                palette[i + 8] = iniColor(ini, QStringLiteral("Color%1Intense").arg(i), palette[i + 8]);
            }
            break;
        }
    }

    for (int i = 0; i < 16; ++i) {
        VTermColor col;
        vterm_color_rgb(&col, static_cast<uint8_t>(palette[i].red()), static_cast<uint8_t>(palette[i].green()),
                         static_cast<uint8_t>(palette[i].blue()));
        vterm_state_set_palette_color(state, i, &col);
    }
    // "粗体 + 显式指定 0-7 号 ANSI 色"自动换成 8-15 号的 Intense 变体——这是
    // Konsole/大多数终端的既定约定(很多 LS_COLORS 配置对目录/可执行文件之类
    // 用"01;3X"，即粗体+基础色，期望终端渲染成对应的亮色版本)，libvterm 默认
    // 关掉这个开关(见 state.c 里 bold_is_highbright 初值为 0)，之前没开，
    // 实测跟真实 QTermWidget 的截图比对过，同样内容它明显更亮，就是这个
    // 开关没开的缘故。这里只处理"显式指定了 0-7 号色"的情况；"没显式换色、
    // 纯粹靠默认前景 + 粗体"的情况在 toQColor() 里单独处理，见那边的注释。
    vterm_state_set_bold_highbright(state, 1);
    VTermColor vfg;
    VTermColor vbg;
    vterm_color_rgb(&vfg, static_cast<uint8_t>(fg.red()), static_cast<uint8_t>(fg.green()),
                     static_cast<uint8_t>(fg.blue()));
    vterm_color_rgb(&vbg, static_cast<uint8_t>(bg.red()), static_cast<uint8_t>(bg.green()),
                     static_cast<uint8_t>(bg.blue()));
    // 用 vterm_screen_set_default_colors()(screen 层)而不是
    // vterm_state_set_default_colors()(state 层，会被 screen 层的同名函数
    // 内部转调)——见 libvterm screen.c 里 vterm_screen_set_default_colors()
    // 的实现：它除了转调 state 层那个函数之外，还会同步更新
    // screen->pen.fg/bg(新写进屏幕的字符从这个"当前默认笔"的颜色继承)以及
    // 回填已经存在的格子。只调 state 层那个的话，screen->pen.fg/bg 永远
    // 停在 libvterm 自己的出厂默认值，新敲的字符全部还是默认底色——这是另一处
    // 独立于"没读设置"之外、之前实测过的"配色不生效"根因，只有 tput setaf
    // 之类显式指定过颜色的输出才会命中调色板(调色板查找是渲染时动态解析，
    // 不受这个 bug 影响)。
    vterm_screen_set_default_colors(m_vtermScreen, &vfg, &vbg);
    m_defaultFg = fg;
    m_defaultBg = bg;
    m_defaultFgIntense = fgIntense;
}

void TermWidget::computeFontVariants()
{
    // 把每种字重变体(含常规)的"每字符前进宽度"精确校准到整数的 m_cellWidth，
    // 否则按格式合并成 run 一次性 drawText()(见 paintEvent() 的性能优化注释)
    // 会累积出肉眼可见的偏移。
    //
    // 这里有个必须用 QFontMetricsF(浮点)而不是 QFontMetrics(整数)的坑，实测
    // 数据(DejaVu Sans Mono 12pt)：
    //   整数 API  horizontalAdvance('M') = 10      <- m_cellWidth 取的这个值
    //   浮点 API  horizontalAdvance('M') = 9.625   <- 字体真正的前进宽度
    // 也就是说字体每画一个字符只前进 9.625px，而我们按格子算位置时用的是
    // 10px。一个 40 字符的 run，实测真实绘制宽度 385px，按格子算却是 400px，
    // 差 15px ≈ 1.5 个字符——run 越长偏得越多。这正是实测"ls 多列输出里，
    // 文件名长的那几行整体左移、短的几行看不出来"的根因(44 字符的
    // jmremote-*.iso 累积约 16px，差不多正好一格半)。
    //
    // 之前这个 lambda 用的是整数 QFontMetrics，算出来的校准量是 10-10=0，
    // 等于完全没生效，白写了一遍。改用 QFontMetricsF 才拿得到 0.375 这个真
    // 正的差值；letterSpacing 本身接受 qreal，不需要取整。
    auto tuneLetterSpacing = [this](QFont f) {
        const QFontMetricsF metrics(f);
        const qreal natural = metrics.horizontalAdvance(QLatin1Char('M'));
        if (!qFuzzyIsNull(m_cellWidth - natural))
            f.setLetterSpacing(QFont::AbsoluteSpacing, m_cellWidth - natural);
        return f;
    };

    // 各变体统一从"还没校准过的原始字体"派生，不要从已经校准过的 m_font 派生
    // ——否则测出来的 natural 已经含 letterSpacing，校准量算出来是 0，看着能
    // 跑但依赖的是"二次校准恰好为 0"这种绕弯的巧合。
    const QFont base = m_font;

    // 常规字体本身也要校准——不是只有粗体/斜体才会偏。
    m_font = tuneLetterSpacing(base);

    QFont bold = base;
    bold.setBold(true);
    m_fontBold = tuneLetterSpacing(bold);

    QFont italic = base;
    italic.setItalic(true);
    m_fontItalic = tuneLetterSpacing(italic);

    QFont boldItalic = base;
    boldItalic.setBold(true);
    boldItalic.setItalic(true);
    m_fontBoldItalic = tuneLetterSpacing(boldItalic);
}

void TermWidget::recalcGrid()
{
    // 不为滚动条预留宽度——滚动条是叠在最右边的悬浮层(见 resizeEvent()里
    // 摆放它的位置)，不挤占内容列数，这样终端始终按窗口实际宽度铺满，不会
    // 因为多出一条固定宽度的"内容区"而在右边留出一截空白。滚动条平时只在
    // 有回滚内容可看时才有实际意义，跟内容重叠在最后一两个字符宽度上是可以
    // 接受的取舍。
    // 可用宽高要扣掉四周的文字边距(左右各一份、上下各一份)，见 kTextMargin。
    //
    // 远程协助时会先 setFixedGrid()：协助方那个控件按**主人的**网格渲染，
    // 不能再按自己窗口大小算——否则同一条字节流在两边换行位置不同，协助方看到
    // 的屏跟主人不一样，指点交流时就对不上了。
    if (m_fixedCols > 0 && m_fixedRows > 0) {
        m_cols = m_fixedCols;
        m_rows = m_fixedRows;
        return;
    }
    m_cols = qMax(1, (width() - 2 * kTextMargin) / m_cellWidth);
    m_rows = qMax(1, (height() - 2 * kTextMargin) / m_cellHeight);
}

void TermWidget::sendInput(const QByteArray &bytes)
{
    // 远程协助正在协助方手里时，主人的输入整个丢弃（互斥控制权，见
    // setLocalInputEnabled() 的说明）。丢弃点放在这里而不是各个 keyPressEvent
    // 分支里：粘贴、输入法、按键三条路都汇到这里。
    if (!m_localInputEnabled)
        return;
    writeToTarget(bytes);
}

void TermWidget::sendRemoteInput(const QByteArray &bytes)
{
    writeToTarget(bytes);
}

void TermWidget::setLocalInputEnabled(bool enabled)
{
    m_localInputEnabled = enabled;
}

void TermWidget::writeToTarget(const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return;
    if (m_externalMode)
        emit outgoingData(bytes);
    else if (m_pty)
        m_pty->write(bytes);
}

void TermWidget::setFixedGrid(int cols, int rows)
{
    m_fixedCols = cols > 0 ? cols : 0;
    m_fixedRows = rows > 0 ? rows : 0;
    recalcGrid();
    if (m_vterm != nullptr) {
        vterm_set_size(m_vterm, m_rows, m_cols);
        updateScrollBarRange();
        update();
    }
}

void TermWidget::onPtyReadyRead()
{
    const QByteArray data = m_pty->readAll();
    if (data.isEmpty())
        return;
    // 走 feedIncoming()：pty 输出与 SSH 外部流从此**共用一个入口**，远程协助
    // 只要在那个入口上接一次就能覆盖两种会话（不用在两处各接一遍）。
    //
    // 这里**不要**再调一次不带参数的 update()：vterm_input_write() 解析过程中
    // libvterm 会通过 cbDamage() 精确告诉我们哪些格子真的变了，cbDamage() 自己
    // 会拿着这个范围调 update(QRect)。再无脑调一次全局 update()，等于把
    // cbDamage() 精心算出来的"只有这一小块变了"直接作废，Qt 每次都要重画整个
    // 可视区域——这正是实测 history 这类命令每次都要 300-400ms、而且不会像
    // 真实终端那样"重复执行时明显变快"的根因。feedIncoming() 里没有 update()，
    // 所以改成转调它不会把这个问题带回来。
    feedIncoming(data);
}

void TermWidget::flushVtermOutput()
{
    char buf[4096];
    size_t len;
    while ((len = vterm_output_read(m_vterm, buf, sizeof(buf))) > 0)
        sendInput(QByteArray(buf, static_cast<int>(len)));
}

bool TermWidget::getCellAt(int viewRow, int col, VTermScreenCell &out) const
{
    if (col < 0 || col >= m_cols || viewRow < 0 || viewRow >= m_rows)
        return false;
    // m_scrollOffset 是"从底部往上翻了多少行"，viewRow 0 是视口顶部——视口
    // 顶部对应的"逻辑行号"(0 是实时屏幕最顶行，负数落在回滚缓冲区里)是
    // viewRow - m_scrollOffset。
    const int logicalRow = viewRow - m_scrollOffset;
    if (logicalRow < 0) {
        // m_scrollback 是"越新越靠后"存的(sb_pushline 每次 push 一行进末尾，
        // 即最靠近实时屏幕顶部的历史行在最后)，从末尾往前数 -logicalRow 行。
        const int sbSize = static_cast<int>(m_scrollback.size());
        const int sbIndex = sbSize + logicalRow;
        if (sbIndex < 0 || sbIndex >= sbSize)
            return false;
        const ScrollbackLine &line = m_scrollback.at(static_cast<size_t>(sbIndex));
        if (col >= line.cells.size())
            return false;
        out = line.cells.at(col);
        return true;
    }
    if (!m_vtermScreen)
        return false;
    VTermPos pos{logicalRow, col};
    return vterm_screen_get_cell(m_vtermScreen, pos, &out) != 0;
}

QString TermWidget::viewRowPlainText(int row, QVector<int> *charToCell) const
{
    QString text;
    if (charToCell != nullptr)
        charToCell->clear();
    for (int col = 0; col < m_cols; ++col) {
        VTermScreenCell cell{};
        if (!getCellAt(row, col, cell) || cell.width == 0)
            continue;
        text += cell.chars[0] != 0 ? QChar(static_cast<char16_t>(cell.chars[0])) : QLatin1Char(' ');
        if (charToCell != nullptr)
            charToCell->append(col);
    }
    return text;
}

void TermWidget::clearHoveredLink()
{
    if (!m_hoveredLink.valid)
        return;
    m_hoveredLink = HoveredLink{};
    setCursor(Qt::IBeamCursor);
    setMouseTracking(true); // 链接悬停需要没有按键时的鼠标移动
    setToolTip(QString());
    update();
}

void TermWidget::updateHoveredLink(const QPoint &pos)
{
    if (!m_vterm) {
        clearHoveredLink();
        return;
    }
    const VTermPos cellPos = posFromPixel(pos);
    if (cellPos.row < 0 || cellPos.row >= m_rows || cellPos.col < 0 || cellPos.col >= m_cols) {
        clearHoveredLink();
        return;
    }

    QVector<int> charToCell;
    const QString line = viewRowPlainText(cellPos.row, &charToCell);
    int charIndex = -1;
    for (int i = 0; i < charToCell.size(); ++i) {
        if (charToCell.at(i) == cellPos.col) {
            charIndex = i;
            break;
        }
    }
    if (charIndex < 0) {
        for (int i = 0; i < charToCell.size(); ++i) {
            if (charToCell.at(i) == cellPos.col - 1) {
                charIndex = i;
                break;
            }
        }
    }
    if (charIndex < 0) {
        clearHoveredLink();
        return;
    }

    static const QRegularExpression urlPattern(
        QStringLiteral(R"RX(https?://[^\s<>"']+)RX"));
    static const QRegularExpression filePattern(
        QStringLiteral(R"RX((?:~|\.{1,2})?(?:[\w.@%+-]+/)+[\w.@%+-]+\.[A-Za-z0-9]+:\d+(?::\d+)?|\b[\w.-]+\.(?:c|h|cc|cpp|hpp|py|js|ts|rs|go|java|rb|php|sh|md|txt|log|conf|ini|json|ya?ml|toml|sql|css|html|xml):\d+(?::\d+)?)RX"));
    static const QRegularExpression hostPattern(
        QStringLiteral(R"RX(\b(?:(?:\d{1,3}\.){3}\d{1,3}|localhost):\d{1,5}\b)RX"));

    QString text;
    int start = -1;
    int end = -1;
    int kind = 0;
    auto findIn = [&](const QRegularExpression &re, int kindValue, QString *out, int *startCol, int *endCol) {
        auto it = re.globalMatch(line);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            int matchEnd = match.capturedEnd(0);
            if (charIndex < match.capturedStart(0) || charIndex >= matchEnd)
                continue;
            QString matched = match.captured(0);
            if (kindValue == 0) {
                while (!matched.isEmpty() && QStringLiteral(".,;:!?)]}").contains(matched.back()))
                    matched.chop(1);
                matchEnd -= match.captured(0).size() - matched.size();
            }
            if (matched.isEmpty())
                continue;
            kind = kindValue;
            *out = matched;
            *startCol = charToCell.value(match.capturedStart(0), cellPos.col);
            *endCol = charToCell.value(qMax(match.capturedStart(0), matchEnd - 1), cellPos.col);
            return true;
        }
        return false;
    };

    if (!findIn(urlPattern, 0, &text, &start, &end) && !findIn(filePattern, 2, &text, &start, &end)
        && !findIn(hostPattern, 1, &text, &start, &end)) {
        clearHoveredLink();
        return;
    }
    if (m_hoveredLink.valid && m_hoveredLink.text == text && m_hoveredLink.row == cellPos.row)
        return;
    m_hoveredLink = HoveredLink{true, cellPos.row, start, end, text, kind};
    setCursor(Qt::PointingHandCursor);
    setToolTip(kind == 0 ? tr("Ctrl+单击在浏览器中打开") : tr("Ctrl+单击复制"));
    update();
}

QString TermWidget::linePlainTextAt(int globalLine, QVector<int> *charToCell) const
{
    QString text;
    if (charToCell != nullptr)
        charToCell->clear();

    const int scrollback = static_cast<int>(m_scrollback.size());
    auto appendCell = [&](const VTermScreenCell &cell, int col) {
        if (cell.width == 0)
            return; // 宽字符的续格
        text += cell.chars[0] != 0 ? QChar(static_cast<char16_t>(cell.chars[0])) : QLatin1Char(' ');
        if (charToCell != nullptr)
            charToCell->append(col);
    };

    if (globalLine < scrollback) {
        const ScrollbackLine &line = m_scrollback[static_cast<size_t>(globalLine)];
        for (int col = 0; col < line.cells.size(); ++col)
            appendCell(line.cells.at(col), col);
        return text;
    }

    const int row = globalLine - scrollback;
    if (row < 0 || row >= m_rows)
        return text;
    for (int col = 0; col < m_cols; ++col) {
        VTermScreenCell cell{};
        vterm_screen_get_cell(m_vtermScreen, VTermPos{row, col}, &cell);
        appendCell(cell, col);
    }
    return text;
}

bool TermWidget::findText(const QString &needle, bool forward)
{
    if (needle.isEmpty()) {
        clearSearchSelection();
        return false;
    }
    if (needle != m_searchNeedle) {
        m_searchNeedle = needle;
        m_searchMatches.clear();
        m_searchIndex = -1;
        const int total = static_cast<int>(m_scrollback.size()) + m_rows;
        for (int line = 0; line < total; ++line) {
            QVector<int> charToCell;
            const QString text = linePlainTextAt(line, &charToCell);
            int pos = 0;
            while ((pos = text.indexOf(needle, pos, Qt::CaseInsensitive)) >= 0) {
                if (pos < charToCell.size())
                    m_searchMatches.append(qMakePair(line, charToCell.at(pos)));
                pos += qMax(1, needle.size());
            }
        }
    }
    if (m_searchMatches.isEmpty())
        return false;

    const int count = m_searchMatches.size();
    m_searchIndex = forward ? (m_searchIndex + 1) % count : (m_searchIndex - 1 + count) % count;
    const QPair<int, int> match = m_searchMatches.at(m_searchIndex);

    const int scrollback = static_cast<int>(m_scrollback.size());
    m_scrollOffset = match.first < scrollback ? qBound(0, scrollback - match.first, scrollback) : 0;
    updateScrollBarRange();

    const int viewRow = match.first - (scrollback - m_scrollOffset);
    if (viewRow < 0 || viewRow >= m_rows)
        return false;
    m_selStart = VTermPos{viewRow, match.second};
    // needle.size() 是 qsizetype（64 位），直接用 qMin 会让结果变成 long long，
    // macOS 的 clang 对 VTermPos 的 int 字段做窄化检查会报错；先收成 int。
    const int endColumn = qMin(match.second + static_cast<int>(needle.size()) - 1, m_cols - 1);
    m_selEnd = VTermPos{viewRow, endColumn};
    m_hasSelection = true;
    m_searchSelectionActive = true;
    update();
    return true;
}

void TermWidget::clearSearchSelection()
{
    const bool hadSearchSelection = m_searchSelectionActive;
    m_searchNeedle.clear();
    m_searchMatches.clear();
    m_searchIndex = -1;
    m_searchSelectionActive = false;
    // 只清"搜索造成的"选区：用户后来自己拖选的文字不能被查找条关闭时顺手清掉。
    if (hadSearchSelection && m_hasSelection) {
        m_hasSelection = false;
        update();
    }
}

QString TermWidget::rowPlainText(int row) const
{
    QString line;
    line.reserve(m_cols);
    for (int col = 0; col < m_cols; ++col) {
        VTermScreenCell cell;
        if (!getCellAt(row, col, cell) || isContinuationCell(cell)) {
            line += QLatin1Char(' ');
            continue;
        }
        line += cellText(cell);
    }
    return line;
}

QString TermWidget::debugScreenText() const
{
    if (!m_vtermScreen)
        return QString();
    QString result;
    for (int row = 0; row < m_rows; ++row) {
        QString line;
        for (int col = 0; col < m_cols; ++col) {
            VTermScreenCell cell;
            if (!getCellAt(row, col, cell)) {
                line += QLatin1Char(' ');
                continue;
            }
            // 宽字符第二格不追加任何字符(不是空格，是真的跳过)，避免纯文本
            // 导出的时候在字符后面多一个空格，见 isContinuationCell() 的注释。
            if (!isContinuationCell(cell))
                line += cellText(cell);
        }
        while (line.endsWith(QLatin1Char(' ')))
            line.chop(1);
        result += line;
        result += QLatin1Char('\n');
    }
    return result;
}

QByteArray TermWidget::snapshotAnsi() const
{
    if (m_vtermScreen == nullptr || m_rows <= 0 || m_cols <= 0)
        return QByteArray();

    QByteArray out;
    out.reserve(m_rows * (m_cols + 16) + 64);

    // 1) 归零属性 → 对齐备用屏幕状态 → 清屏。
    //
    // 清屏是给"重新补一屏"（重连后、对端重新上线）用的：协助方手里可能还留着
    // 上一次的画面，不擦掉就会跟这一份叠在一起。备用屏幕状态一起带过去，是为了
    // 让主人正在 vim 里时那份画面落在协助方的备用屏幕上——不带的话，协助方的
    // 普通屏幕会被 vim 的画面涂满，等主人退出 vim 就成了一眼看不懂的东西。
    // 1049 关闭在本来就是普通屏时是空操作（libvterm 只在切到备用屏时才清屏）。
    out += "\x1b[0m";
    out += m_altScreen ? "\x1b[?1049h" : "\x1b[?1049l";
    out += m_cursorVisible ? "\x1b[?25h" : "\x1b[?25l";
    out += "\x1b[H\x1b[2J";

    // 2) 逐行重画。每行只画到"最后一个有内容的格子"，右边的空白不画——画了不
    //    带任何信息，还会让末尾的自动换行与光标位置变复杂。
    //
    // 用的是 vterm_screen_get_cell() 而不是 getCellAt()：后者会跟着主人的
    // m_scrollOffset 走，主人往上翻历史时协助方就会拿到一屏"主人正在看的旧
    // 内容"，而他的输入进的却是实时屏幕，对不上。快照要的始终是实时屏幕。
    QVector<VTermScreenCell> cells(m_cols);
    for (int row = 0; row < m_rows; ++row) {
        int lastCol = -1;
        for (int col = 0; col < m_cols; ++col) {
            VTermScreenCell &cell = cells[col];
            cell = VTermScreenCell{};
            if (vterm_screen_get_cell(m_vtermScreen, VTermPos{row, col}, &cell) == 0)
                continue; // 取不到就当空白（越界才会发生）
            if (isContinuationCell(cell) || cellHasVisibleContent(cell))
                lastCol = col;
        }

        if (lastCol >= 0) {
            QByteArray lastSgr;
            for (int col = 0; col <= lastCol; ++col) {
                const VTermScreenCell &cell = cells.at(col);
                if (isContinuationCell(cell))
                    continue; // 宽字符的第二格不写字形，它左边那格已经占了两位
                const QByteArray sgr = cellSgr(cell);
                if (sgr != lastSgr) {
                    out += sgr;
                    lastSgr = sgr;
                }
                out += cellText(cell).toUtf8();
            }
        }
        // 行尾：**最后一行不写换行**——在最后一行写 "\n" 会让终端滚屏，整屏
        // 就整体上移一行、光标位置也跟着错。前面每行都要写，空行也得写（空行
        // 不写换行，后面那一行的内容就跑到这一行上来了）。
        if (row + 1 < m_rows)
            out += "\x1b[0m\r\n";
    }

    // 3) 把光标放到主人那边的位置。越界值夹回范围内：libvterm 理论上不会给出
    //    超出网格的位置，但这里不该因为一个越界值产出一段坏字节流。
    const int cursorRow = qBound(0, m_cursorPos.row, m_rows - 1);
    const int cursorCol = qBound(0, m_cursorPos.col, m_cols - 1);
    out += "\x1b[0m\x1b[";
    out += QByteArray::number(cursorRow + 1);
    out += ';';
    out += QByteArray::number(cursorCol + 1);
    out += 'H';
    return out;
}

bool TermWidget::isRowContinuation(int viewRow) const
{
    const int logicalRow = viewRow - m_scrollOffset;
    if (logicalRow < 0) {
        // 历史行：标记在推入回滚缓冲区时一起存下来了，见 cbSbPushline4()。
        const int sbSize = static_cast<int>(m_scrollback.size());
        const int sbIndex = sbSize + logicalRow;
        if (sbIndex < 0 || sbIndex >= sbSize)
            return false;
        return m_scrollback.at(static_cast<size_t>(sbIndex)).continuation;
    }
    if (m_vtermState == nullptr || logicalRow >= m_rows)
        return false;
    return vterm_state_get_lineinfo(m_vtermState, logicalRow)->continuation != 0;
}

QString TermWidget::selectedText() const
{
    if (!m_hasSelection)
        return QString();
    return debugSelectionText(m_selStart, m_selEnd);
}

QString TermWidget::debugSelectionText(VTermPos start, VTermPos end) const
{
    VTermPos a = start;
    VTermPos b = end;
    if (vterm_pos_cmp(a, b) > 0)
        std::swap(a, b);

    // 一条逻辑行被自动折成几行显示时，屏幕上的行边界**不是**文本里的换行。
    // 之前每行都无条件拼一个 '\n'，于是复制出去的内容粘回 shell 就多出真换行
    // (bracketed paste 下 readline 把它当输入缓冲区里的换行：看起来是两行、
    // 按 Home 却回到整个缓冲区的行首，用户看到的就是这个)。现在按 libvterm 的
    // lineinfo.continuation 判断：被折行接上来的那一行前面不写换行。
    QString out;
    for (int row = a.row; row <= b.row; ++row) {
        if (row != a.row && !isRowContinuation(row))
            out += QLatin1Char('\n');

        const int startCol = (row == a.row) ? a.col : 0;
        const int endCol = (row == b.row) ? (b.col + 1) : m_cols;
        QString line;
        bool lastCellBlank = false;
        for (int col = startCol; col < endCol && col < m_cols; ++col) {
            VTermScreenCell cell;
            if (!getCellAt(row, col, cell) || isContinuationCell(cell))
                continue;
            lastCellBlank = cell.chars[0] == 0;
            line += cellText(cell);
        }
        if (isRowContinuation(row + 1)) {
            // 这一行是被自动换行折出来的、后面还有同一行的内容：中间的空白
            // 一律保留(裁掉等于改坏原文，比如对齐的表格)。**只**处理一种例外：
            // 宽字符正好跨不过行尾时 libvterm 会在最后一格留一个空白占位，那
            // 不是原文内容，多复制出来会让粘贴结果多一个空格。
            if (endCol >= m_cols && lastCellBlank && line.endsWith(QLatin1Char(' ')))
                line.chop(1);
        } else {
            while (line.endsWith(QLatin1Char(' ')))
                line.chop(1);
        }
        out += line;
    }
    return out;
}

void TermWidget::copySelection()
{
    const QString text = selectedText();
    if (!text.isEmpty())
        QGuiApplication::clipboard()->setText(text);
}

void TermWidget::updatePrimarySelection()
{
    // X11/Wayland 的"主选区"(PRIMARY)：**只要选中就写**，跟剪贴板
    // (CLIPBOARD)是两套独立的东西。中键粘贴粘的是 PRIMARY，不是剪贴板——
    // 这是 Linux 终端的标准行为，也是设置页里"选中即复制"那个开关**管不着**
    // 的部分：那个开关控制的是要不要额外往 CLIPBOARD 里也放一份（默认关），
    // 而 PRIMARY 无条件跟着选区走。
    //
    // supportsSelection() 在没有 PRIMARY 概念的平台(Windows/macOS)返回 false，
    // 那里这个调用就是空操作，不用 #ifdef。
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (!clipboard->supportsSelection())
        return;
    const QString text = selectedText();
    if (!text.isEmpty())
        clipboard->setText(text, QClipboard::Selection);
}

void TermWidget::pasteFromClipboard()
{
    pasteText(QGuiApplication::clipboard()->text());
}

void TermWidget::insertText(const QString &text)
{
    if (!m_vterm || text.isEmpty())
        return;
    // 片段/运行手册可能是多行的。整段走 **bracketed paste** 一次性送进去：
    // 换行用 unichar 发 0x0A（paste 负载的一部分），不是 VTERM_KEY_ENTER——
    // 后者会让 shell 每行立刻执行，而"插入片段"的约定是不自动执行。末尾的
    // 换行裁掉，避免 readline 里多出一个空行。
    QString content = text;
    while (content.endsWith(QLatin1Char('\n')) || content.endsWith(QLatin1Char('\r')))
        content.chop(1);
    if (content.trimmed().isEmpty())
        return;
    if (m_scrollOffset != 0)
        scrollToBottom();
    // 跟粘贴一样走 bracketed paste：shell 会把这段当成"一次粘贴"，不会把
    // 里面的字符逐个当成键盘输入（避免 Tab 触发补全之类）。
    vterm_keyboard_start_paste(m_vterm);
    for (uint cp : content.toUcs4())
        vterm_keyboard_unichar(m_vterm, cp, VTERM_MOD_NONE);
    vterm_keyboard_end_paste(m_vterm);
    flushVtermOutput();
}

void TermWidget::pasteText(QString text)
{
    if (!m_vterm || text.isEmpty())
        return;
    // 对齐原来 QTermWidget 时代 setTrimPastedTrailingNewlines(true) 的行为：
    // 裁掉粘贴内容末尾的换行，避免多出一次空回车。
    while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
        text.chop(1);
    if (text.isEmpty())
        return;

    const QStringList lines = text.split(QLatin1Char('\n'));
    // 对齐 setConfirmMultilinePaste(true)：超过 3 行时先问一次，避免误粘贴
    // 脚本片段直接被 shell 执行。中键粘贴同样要问——它比 Ctrl+V 更容易误触。
    if (lines.size() > 3) {
        const auto reply =
            QMessageBox::question(this, tr("粘贴确认"),
                                   tr("即将粘贴 %1 行内容，确定要粘贴吗？").arg(lines.size()),
                                   QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (reply != QMessageBox::Yes)
            return;
    }

    if (m_scrollOffset != 0)
        scrollToBottom();

    // libvterm 自带 bracketed paste 支持——start/end 之间发的内容会被 shell
    // (如果它请求了 bracketed paste 模式，大多数现代 shell 默认请求)当成
    // "一次粘贴"整体处理，不会被 readline 逐字符当成敲键盘(比如粘贴内容里的
    // Tab 不会触发命令补全)。
    vterm_keyboard_start_paste(m_vterm);
    const QList<uint> codepoints = text.toUcs4();
    for (uint cp : codepoints) {
        if (cp == static_cast<uint>('\n'))
            vterm_keyboard_key(m_vterm, VTERM_KEY_ENTER, VTERM_MOD_NONE);
        else
            vterm_keyboard_unichar(m_vterm, cp, VTERM_MOD_NONE);
    }
    vterm_keyboard_end_paste(m_vterm);
    flushVtermOutput();
}

void TermWidget::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    // event->rect() 是这次真正需要重画的那一小块(见 cbDamage()/onPtyReadyRead()
    // 的改动)——只填充、只重画这一块，不是无脑铺满整个 widget。QPainter 在
    // paintEvent 里本来就隐式裁剪到这个区域，这里显式用 dirty 而不是
    // rect()/全量网格，是为了让下面按行列范围限定重画的逻辑跟这个区域对上，
    // 没被标脏的格子完全不会被摸到，直接复用 Qt 自己的 backing store。
    const QRect dirty = event->rect();
    painter.fillRect(dirty, m_defaultBg);
    painter.setFont(m_font);

    if (!m_vtermScreen)
        return;

    // 背景已经按 widget 自己的坐标铺过了(包含四周边距那一圈)，下面所有按
    // 格子算的绘制坐标统一平移 kTextMargin，这样不用在每处 runRect/selRect/
    // cursorRect 里各加一遍偏移。对应地，下面从 dirty 反推行范围时要先把这个
    // 偏移减掉，坐标系才对得上。
    painter.translate(kTextMargin, kTextMargin);

    // 按"前景色/背景色/粗体/斜体都相同的连续格子"合并成一段一次性画完，而
    // 不是每个格子单独调一次 setFont()/drawText()——QPainter 的
    // setFont()/drawText() 单字符调用开销很大(涉及字体匹配/整形)，之前逐格
    // 画法在 history 这类大段纯文本滚屏输出下实测比 QTermWidget 慢了近 10 倍
    // (200ms vs ~2s)，一行 80 个格子几乎总是同一种格式，合并成一次 drawText
    // 之后调用次数从"格子数"降到"格式变化次数"，纯文本场景基本等于"行数"。
    //
    // 行范围限定在 dirty 矩形内——没有这一步，即使 cbDamage()/update(QRect)
    // 已经把"哪块真的变了"算得再精确，这里还是会把 m_rows 行全部重新扫一遍
    // /重新画一遍，того精确的脏矩形就白算了；真实终端(QTermWidget/Konsole)
    // 重复执行同一条命令明显更快，靠的就是这类"没变的区域完全不碰"的优化，
    // 之前这里没做，是实测 history 每次都要 300-400ms、且不会像真实终端
    // 那样重复执行会变快的根本原因。
    const int rowStart = qBound(0, (dirty.top() - kTextMargin) / m_cellHeight, m_rows);
    const int rowEnd = qBound(0, (dirty.bottom() - kTextMargin) / m_cellHeight + 1, m_rows);
    // 列范围也要按 dirty 限定，跟行范围对称——之前只限定了行，每次重绘都要
    // 把这几行的全部 m_cols 列扫一遍。光标移动这种"只脏 1-2 格"的场景下，
    // 实测一次 paint 平均要 4ms(窗口大的时候格子上万个)，绝大部分都浪费在
    // 扫描根本没标脏的列上了。往左多算一格是因为宽字符(CJK)的本体格可能
    // 落在 dirty 左边界外、它的第二格才在里面，不多带一格会把这个字漏掉。
    const int colStart = qBound(0, (dirty.left() - kTextMargin) / m_cellWidth - 1, m_cols);
    const int colEnd = qBound(0, (dirty.right() - kTextMargin) / m_cellWidth + 1, m_cols);
    for (int row = rowStart; row < rowEnd; ++row) {
        int col = colStart;
        while (col < colEnd) {
            VTermScreenCell cell;
            if (!getCellAt(row, col, cell)) {
                ++col;
                continue;
            }
            if (isContinuationCell(cell)) {
                ++col;
                continue;
            }

            const QColor bg = toQColor(cell, m_vtermScreen, false, m_defaultFgIntense);
            const QColor fg = toQColor(cell, m_vtermScreen, true, m_defaultFgIntense);
            const bool bold = cell.attrs.bold;
            const bool italic = cell.attrs.italic;
            const int startWidthCells = cell.width > 0 ? cell.width : 1;

            const int runStartCol = col;
            QString runText = cellText(cell);
            int runWidthCells = startWidthCells;
            col += runWidthCells;

            // 宽字符(CJK 等)不参与合并成多字符的 run——字体对宽字符的实际
            // "字形前进宽度"往往不精确等于 2 倍窄字符宽度(等宽字体的"等宽"
            // 通常只保证西文字符本身，双宽字符的 advance 由字体自己的 CJK
            // 字形决定)，如果混进同一次 drawText() 调用，Qt 按字体自己的
            // 自然排版前进量摆放字符，跟按 m_cellWidth 整数倍算出来的格子
            // 边界会逐渐产生偏移——多字符累积下来就是实测出现的"ls 多列布局
            // 里部分内容不对齐"(ls 自己按正确的显示宽度算好了每列该留多少
            // 空格，但我们画出来的宽字符没有精确落在它该在的格子里，后面的
            // 列跟着整体偏移)。宽字符固定单独一次 drawText()，画在它自己
            // 精确的格子矩形里；只有连续的窄字符(各自等宽字体 advance 应该
            // 精确等于 m_cellWidth)才安全合并成一次调用。
            if (startWidthCells == 1) {
                while (col < colEnd) {
                    VTermScreenCell next;
                    if (!getCellAt(row, col, next))
                        break;
                    if (isContinuationCell(next)) {
                        ++col;
                        ++runWidthCells;
                        continue;
                    }
                    const int nextWidthCells = next.width > 0 ? next.width : 1;
                    if (nextWidthCells != 1)
                        break; // 宽字符不合并进来，见上面注释
                    // 先比不用算颜色的属性，属性就不一样的话直接断，省掉两次
                    // 颜色换算——ls 那种"一段颜色连着一段"的输出里，run 边界
                    // 本来就多，这个短路能省下不少 vterm_screen_convert_color
                    // _to_rgb() 调用(实测渲染是解析耗时的 5 倍，这里是热点)。
                    if (next.attrs.bold != bold || next.attrs.italic != italic)
                        break;
                    if (toQColor(next, m_vtermScreen, false, m_defaultFgIntense) != bg
                        || toQColor(next, m_vtermScreen, true, m_defaultFgIntense) != fg)
                        break;
                    runText += cellText(next);
                    col += 1;
                    runWidthCells += 1;
                }
            }

            const QRect runRect(runStartCol * m_cellWidth, row * m_cellHeight, m_cellWidth * runWidthCells,
                                 m_cellHeight);
            if (bg != m_defaultBg)
                painter.fillRect(runRect, bg);

            if (runText.trimmed().isEmpty())
                continue; // 纯空格的一段在默认背景上什么都看不见，不用画

            painter.setPen(fg);
            // 用预先算好、letterSpacing 已经校准过的字体变体(见
            // computeFontVariants() 的注释)，不是每个 run 现场 new 一个
            // QFont——既避免了粗体/斜体字形前进宽度跟格子宽度不一致导致的
            // 累积偏移(ls 给目录/可执行文件上色几乎总是"粗体+颜色"一起用，
            // 撞上的概率很高)，也省了每个 run 一次 QFont 构造+字体匹配的
            // 开销。
            //
            // 宽字符(CJK)这里不做任何额外处理，跟窄字符一样从自己格子的左
            // 边界左对齐画出去——记录一个踩过的坑免得以后又"修"回去：等宽
            // 字体的双宽字形通常比"2 倍窄字符宽度"窄(实测 DejaVu Sans Mono
            // 中文字形 15px，2*m_cellWidth 是 18px，差 3px)，这 3px 空白怎么
            // 都存在，只是落在字形哪一侧的区别。曾经用 letterSpacing 把双宽
            // 字符的 advance 校准到 18px 想消掉它，结果 Qt 把多出来的间距加
            // 在了字形**前面**，视觉上变成"中文字左边多一道空隙"(`8月` 画成
            // `8 月`)，跟真实 QTermWidget 正好相反——它是左边紧贴、空白落在
            // 右边。所以正确做法就是什么都不做。
            if (bold && italic)
                painter.setFont(m_fontBoldItalic);
            else if (bold)
                painter.setFont(m_fontBold);
            else if (italic)
                painter.setFont(m_fontItalic);
            else
                painter.setFont(m_font);
            painter.drawText(runRect.x(), runRect.y() + m_cellAscent, runText);
        }
    }

    // 选区高亮——单独一遍在正常内容画完之后叠一层半透明矩形，不塞进上面按
    // 格式合并 run 的比较逻辑里(那段是性能关键路径，不应该为了选区这种通常
    // 只占一小块屏幕的功能而复杂化)；开销只跟选区大小成正比，不是整屏。
    if (m_hasSelection) {
        VTermPos a = m_selStart;
        VTermPos b = m_selEnd;
        if (vterm_pos_cmp(a, b) > 0)
            std::swap(a, b);
        const QColor highlight(255, 255, 255, 70);
        for (int row = a.row; row <= b.row && row < m_rows; ++row) {
            const int startCol = (row == a.row) ? a.col : 0;
            const int endCol = (row == b.row) ? (b.col + 1) : m_cols;
            if (startCol >= endCol)
                continue;
            const QRect selRect(startCol * m_cellWidth, row * m_cellHeight, (endCol - startCol) * m_cellWidth,
                                 m_cellHeight);
            painter.fillRect(selRect, highlight);
        }
    }

    // 光标/输入法组字预览只在"停在最新输出"(没有往回滚)时画——回滚缓冲区里
    // 的历史行不存在"光标在哪"这个概念。
    if (m_scrollOffset == 0) {
        if (!m_preeditText.isEmpty()) {
            const QRect preRect(m_cursorPos.col * m_cellWidth, m_cursorPos.row * m_cellHeight,
                                 m_cellWidth * m_preeditText.size(), m_cellHeight);
            painter.fillRect(preRect, QColor(60, 90, 120));
            painter.setPen(Qt::white);
            painter.setFont(m_font);
            painter.drawText(preRect.x(), preRect.y() + m_cellAscent, m_preeditText);
            painter.setPen(QColor(255, 255, 255, 180));
            painter.drawLine(preRect.bottomLeft(), preRect.bottomRight());
        } else if (m_cursorVisible && m_cursorBlinkOn && hasFocus()) {
            const QRect cursorRect(m_cursorPos.col * m_cellWidth, m_cursorPos.row * m_cellHeight, m_cellWidth,
                                    m_cellHeight);
            const QColor cursorColor(255, 255, 255, 160);
            if (m_cursorShape == QStringLiteral("bar"))
                painter.fillRect(QRect(cursorRect.left(), cursorRect.top(), 2, cursorRect.height()), cursorColor);
            else if (m_cursorShape == QStringLiteral("underline"))
                painter.fillRect(QRect(cursorRect.left(), cursorRect.bottom() - 1, cursorRect.width(), 2),
                                  cursorColor);
            else
                painter.fillRect(cursorRect, QColor(255, 255, 255, 120));
        }
    }

    // 悬停链接下划线（画在字符底部，不改变文字本身）。
    if (m_hoveredLink.valid && m_hoveredLink.row >= 0 && m_hoveredLink.row < m_rows) {
        const QRect linkRect(m_hoveredLink.startCol * m_cellWidth,
                             m_hoveredLink.row * m_cellHeight + m_cellHeight - 2,
                             (m_hoveredLink.endCol - m_hoveredLink.startCol + 1) * m_cellWidth, 1);
        painter.fillRect(linkRect, theme::accent());
    }
}

void TermWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    recalcGrid();
    if (m_scrollBar)
        m_scrollBar->setGeometry(width() - kScrollBarWidth, 0, kScrollBarWidth, height());
    // 窗口最大化/还原会改变网格，高亮区的内容已经重排了，清掉搜索高亮。
    if (m_searchSelectionActive)
        clearSearchSelection();
    clearHoveredLink();
    if (m_vterm) {
        vterm_set_size(m_vterm, m_rows, m_cols);
        // **两种模式都发**。外部字节流模式（SSH）是拿它去改远端 pty 尺寸；
        // 本地 pty 模式是给远程协助用的——主人的窗口尺寸一变，这个网格就不再
        // 是协助方手里那个了，得让他跟着换（AssistHost 接这个信号重发 meta），
        // 不然两端换行位置对不上，协助方看到的是一屏错位的东西。本地 pty 那边
        // 照旧自己 resize（下面），不依赖这个信号。
        emit resizeRequested(m_cols, m_rows);
        if (!m_externalMode && m_pty)
            m_pty->resize(static_cast<qint16>(m_cols), static_cast<qint16>(m_rows));
    }
    updateScrollBarRange();
    // resize 改变了 m_cols/m_rows，等于整个网格重新排布——paintEvent() 现在
    // 只重画 event->rect() 那一小块(见那边的改动)，resize 之后必须显式要一次
    // 全量重画，不能指望"之前哪块脏了"这类局部信息还有意义。resize 本身是
    // 低频事件，这里跟性能优化不冲突。
    update();
}

void TermWidget::keyPressEvent(QKeyEvent *event)
{
    if (!m_vterm)
        return;

#ifdef Q_OS_MACOS
    // macOS 的修饰键映射跟 Linux/Windows 相反：物理 Command = Qt::ControlModifier，
    // 物理 Control = Qt::MetaModifier。终端语义里的「Ctrl+C」指的是**物理 Control**，
    // 而 Command+C 是复制。之前这里只看 Qt::ControlModifier，结果：
    //   - 按物理 Ctrl+C 走不到控制字符分支，远端收不到 ^C；
    //   - 按 Command+C 反而被当成 Ctrl+C，往远端发了 0x03（选中文字后按 Cmd+C
    //     复制，远端就中断了）。
    // 先按 macOS 习惯处理 Command 组合，再在下面把物理 Control 归一成 Ctrl。
    if (event->modifiers() & Qt::ControlModifier) {
        if (event->key() == Qt::Key_C) {
            copySelection();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_V) {
            pasteFromClipboard();
            event->accept();
            return;
        }
        // 其余 Command 组合（Cmd+K 之类）不能落进默认分支变成一个普通字符。
        event->accept();
        return;
    }
#endif

    // 复制/粘贴快捷键——跟 TerminalSessionBase 用的是同一套 ShortcutRegistry
    // id(terminal.copy/terminal.paste)，用户在设置页改的键位这里立刻生效。
    // TermWidget 自己的按键处理是我们自己的代码(不像 QTermWidget 是编译好的
    // 第三方库)，直接在这里判断即可，不需要 TerminalSessionBase 那套装
    // eventFilter() 抢在库处理之前拦截的迂回办法。
    const QKeySequence pressed(event->keyCombination());
    auto &registry = ShortcutRegistry::instance();
    if (!pressed.isEmpty() && pressed == registry.current(QStringLiteral("terminal.copy"))) {
        copySelection();
        event->accept();
        return;
    }
    if (!pressed.isEmpty() && pressed == registry.current(QStringLiteral("terminal.paste"))) {
        pasteFromClipboard();
        event->accept();
        return;
    }

    // 回滚缓冲区的滚动快捷键——键位照抄真实终端的 keytab(见
    // design/sources/qtermwidget-2.1.0/lib/ExtendedDefaultTranslator.h 里
    // `key Prior +Shift-AppScreen : scrollPageUp` 那几条)：Shift+PageUp/
    // PageDown 翻页、Shift+Up/Down 翻行。跟那边的 `-AppScreen` 条件一致，
    // 只在非备用屏幕下自己吃掉这些键；vim/less/htop 这类切到备用屏幕的全屏
    // 应用有自己的翻页逻辑(而且备用屏幕本来也没有回滚缓冲区)，那种情况下
    // 要原样转发给应用，不能拦。
    if ((event->modifiers() & Qt::ShiftModifier) && !m_altScreen) {
        const int pageLines = qMax(1, m_rows - 1); // 翻页留一行重叠，跟大多数终端一致
        switch (event->key()) {
        case Qt::Key_PageUp:
            scrollByLines(pageLines);
            event->accept();
            return;
        case Qt::Key_PageDown:
            scrollByLines(-pageLines);
            event->accept();
            return;
        case Qt::Key_Up:
            scrollByLines(1);
            event->accept();
            return;
        case Qt::Key_Down:
            scrollByLines(-1);
            event->accept();
            return;
        default:
            break;
        }
    }

    // 正在回滚看历史时，只有"真的往 shell 发字符"这个动作才跳回底部——复制/
    // 粘贴不算(可能就是想复制历史里的内容)，上面两个分支已经提前 return，
    // 走到这里说明确实要发一个按键进 shell 了。
    if (m_scrollOffset != 0)
        scrollToBottom();

    // macOS 上把物理 Control（Qt 的 MetaModifier）当成终端的 Ctrl；Command
    // 已经被上面的分支吃掉，不参与终端修饰位。
    Qt::KeyboardModifiers terminalModifiers = event->modifiers();
#ifdef Q_OS_MACOS
    terminalModifiers &= ~Qt::ControlModifier;
    if (event->modifiers() & Qt::MetaModifier)
        terminalModifiers |= Qt::ControlModifier;
#endif

    VTermModifier mod = VTERM_MOD_NONE;
    if (terminalModifiers & Qt::ShiftModifier)
        mod = static_cast<VTermModifier>(mod | VTERM_MOD_SHIFT);
    if (terminalModifiers & Qt::AltModifier)
        mod = static_cast<VTermModifier>(mod | VTERM_MOD_ALT);
    if (terminalModifiers & Qt::ControlModifier)
        mod = static_cast<VTermModifier>(mod | VTERM_MOD_CTRL);

    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        emit commandSubmitted();
        vterm_keyboard_key(m_vterm, VTERM_KEY_ENTER, mod);
        break;
    case Qt::Key_Backspace:
        vterm_keyboard_key(m_vterm, VTERM_KEY_BACKSPACE, mod);
        break;
    case Qt::Key_Tab:
        vterm_keyboard_key(m_vterm, VTERM_KEY_TAB, mod);
        break;
    case Qt::Key_Backtab:
        // Shift+Tab：Qt 把它归一成 Key_Backtab(而且不带 ShiftModifier)，终端里
        // 要发的是 CSI Z。libvterm 没有单独的 BACKTAB 键，它认的是"TAB + SHIFT
        // 修饰"，所以这里显式传 VTERM_MOD_SHIFT，不能沿用上面那几个修饰位。
        vterm_keyboard_key(m_vterm, VTERM_KEY_TAB, VTERM_MOD_SHIFT);
        break;
    case Qt::Key_Escape:
        vterm_keyboard_key(m_vterm, VTERM_KEY_ESCAPE, mod);
        break;
    case Qt::Key_Up:
        vterm_keyboard_key(m_vterm, VTERM_KEY_UP, mod);
        break;
    case Qt::Key_Down:
        vterm_keyboard_key(m_vterm, VTERM_KEY_DOWN, mod);
        break;
    case Qt::Key_Left:
        vterm_keyboard_key(m_vterm, VTERM_KEY_LEFT, mod);
        break;
    case Qt::Key_Right:
        vterm_keyboard_key(m_vterm, VTERM_KEY_RIGHT, mod);
        break;
    case Qt::Key_Home:
        vterm_keyboard_key(m_vterm, VTERM_KEY_HOME, mod);
        break;
    case Qt::Key_End:
        vterm_keyboard_key(m_vterm, VTERM_KEY_END, mod);
        break;
    case Qt::Key_PageUp:
        vterm_keyboard_key(m_vterm, VTERM_KEY_PAGEUP, mod);
        break;
    case Qt::Key_PageDown:
        vterm_keyboard_key(m_vterm, VTERM_KEY_PAGEDOWN, mod);
        break;
    case Qt::Key_Delete:
        vterm_keyboard_key(m_vterm, VTERM_KEY_DEL, mod);
        break;
    default: {
        // Ctrl+字母/符号(比如 Ctrl+C/Ctrl+L)——QKeyEvent::text() 在按住 Ctrl
        // 时给的已经是"控制字符转换过"之后的结果(比如 Ctrl+C 给的是 0x03)，
        // 但 vterm_keyboard_unichar() 期望收到未转换的原始字符本身，它自己
        // 会按 VTERM_MOD_CTRL 做一次 &0x1f 转换——两边都转换一次会让 libvterm
        // 内部"要不要用 CSI u 转义"那段判断走错分支，实际发出一串终端根本
        // 不认识的转义序列而不是单字节控制码，这正是实测 Ctrl+C/Ctrl+L 完全
        // 不起作用的根因(见 libvterm keyboard.c 里 vterm_keyboard_unichar()
        // 的实现)。用 event->key()(未经修饰键转换的物理键；Qt::Key 枚举里
        // 可打印 ASCII 范围的键值本来就等于对应字符的 ASCII 码，字母键固定是
        // 大写)转小写，让 libvterm 自己去做转换。
        if ((terminalModifiers & Qt::ControlModifier) && event->key() >= Qt::Key_Space
            && event->key() <= Qt::Key_AsciiTilde) {
            const uint32_t codepoint = static_cast<uint32_t>(QChar::toLower(static_cast<char16_t>(event->key())));
            vterm_keyboard_unichar(m_vterm, codepoint, mod);
            break;
        }
        const QString text = event->text();
        if (!text.isEmpty()) {
            const char32_t codepoint = text.toUcs4().first();
            vterm_keyboard_unichar(m_vterm, static_cast<uint32_t>(codepoint), mod);
        } else {
            return; // 纯修饰键(Shift/Ctrl 自己)、没有对应输出，不用继续
        }
    }
    }

    flushVtermOutput();
    event->accept();
}

void TermWidget::inputMethodEvent(QInputMethodEvent *event)
{
    if (!m_vterm) {
        event->accept();
        return;
    }

    if (!event->commitString().isEmpty()) {
        if (m_scrollOffset != 0)
            scrollToBottom();
        // 逐 codepoint 发送，走跟物理按键输入同一条管线(vterm_keyboard_unichar
        // + flushVtermOutput())——toUcs4() 已经处理了代理对，不用自己拼。
        const QList<uint> codepoints = event->commitString().toUcs4();
        for (uint cp : codepoints)
            vterm_keyboard_unichar(m_vterm, cp, VTERM_MOD_NONE);
        flushVtermOutput();
    }
    m_preeditText = event->preeditString();
    update();
    event->accept();
}

QVariant TermWidget::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImCursorRectangle:
        // 同样要带上 kTextMargin——输入法候选框按这个矩形定位，不加边距会
        // 偏一个像素，跟光标实际画出来的位置对不上。
        return QRect(m_cursorPos.col * m_cellWidth + kTextMargin, m_cursorPos.row * m_cellHeight + kTextMargin,
                      m_cellWidth, m_cellHeight);
    case Qt::ImFont:
        return m_font;
    default:
        return QWidget::inputMethodQuery(query);
    }
}

VTermPos TermWidget::posFromPixel(const QPoint &p) const
{
    // 减掉四周的文字边距再换算格子坐标——paintEvent() 那边是整体平移了
    // kTextMargin 之后再按格子画的，这里是反过来把鼠标坐标换回格子，两边
    // 必须对称，否则贴着左/上边缘点击会算错一格。
    const int col = qBound(0, (p.x() - kTextMargin) / m_cellWidth, m_cols - 1);
    const int row = qBound(0, (p.y() - kTextMargin) / m_cellHeight, m_rows - 1);
    return VTermPos{row, col};
}

void TermWidget::mousePressEvent(QMouseEvent *event)
{
    // 中键粘贴主选区——Linux 终端的标准操作。粘的是 PRIMARY 而不是剪贴板，
    // 见 updatePrimarySelection() 的注释。没有 PRIMARY 概念的平台上
    // supportsSelection() 为 false，中键就什么都不做（而不是错误地去粘剪贴板）。
    if (event->button() == Qt::MiddleButton) {
        QClipboard *clipboard = QGuiApplication::clipboard();
        if (clipboard->supportsSelection())
            pasteText(clipboard->text(QClipboard::Selection));
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    if (m_hoveredLink.valid
        && (event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))) {
        emit linkActivated(m_hoveredLink.text, m_hoveredLink.kind);
        event->accept();
        return;
    }

    const VTermPos pos = posFromPixel(event->pos());
    // 三击选行——Qt 没有原生的"三击"事件，自己用间隔计时器判连续点击次数：
    // 400ms 内、同一个格子，才算"连续点击"，1=按字符选区起点，2=选词，
    // 3=选行，超过 3 从 1 重新循环。
    const bool sameCellAsLast = m_lastClickPos.row == pos.row && m_lastClickPos.col == pos.col;
    const bool withinInterval = m_clickTimer.isValid() && m_clickTimer.elapsed() < 400;
    m_clickCount = (sameCellAsLast && withinInterval) ? (m_clickCount % 3) + 1 : 1;
    m_clickTimer.start();
    m_lastClickPos = pos;
    m_selecting = true;
    m_searchSelectionActive = false;

    if (m_clickCount == 2) {
        const QString line = rowPlainText(pos.row);
        int left = pos.col;
        int right = pos.col;
        if (pos.col < line.size() && !line.at(pos.col).isSpace()) {
            while (left > 0 && !line.at(left - 1).isSpace())
                --left;
            while (right + 1 < line.size() && !line.at(right + 1).isSpace())
                ++right;
        }
        m_selStart = VTermPos{pos.row, left};
        m_selEnd = VTermPos{pos.row, right};
        m_hasSelection = true;
        // 双击/三击在**按下**这一刻就定下了选区，不经过"拖动再释放"那条路，
        // 所以主选区要在这里写；只在 mouseReleaseEvent 里写的话，双击选词
        // 之后中键粘出来的还是上一次的内容。
        updatePrimarySelection();
        if (m_copyOnSelect)
            copySelection();
    } else if (m_clickCount == 3) {
        m_selStart = VTermPos{pos.row, 0};
        m_selEnd = VTermPos{pos.row, m_cols - 1};
        m_hasSelection = true;
        updatePrimarySelection();
        if (m_copyOnSelect)
            copySelection();
    } else {
        m_selStart = pos;
        m_selEnd = pos;
        m_hasSelection = false; // 单击本身不算选区，拖动才算，见 mouseMoveEvent()
    }

    update();
    event->accept();
}

void TermWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_selecting) {
        updateHoveredLink(event->pos());
        QWidget::mouseMoveEvent(event);
        return;
    }
    clearHoveredLink();
    const VTermPos pos = posFromPixel(event->pos());
    if (pos.row != m_selEnd.row || pos.col != m_selEnd.col) {
        m_selEnd = pos;
        if (pos.row != m_selStart.row || pos.col != m_selStart.col)
            m_hasSelection = true;
        update();
    }
    event->accept();
}

void TermWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    m_selecting = false;
    if (m_hasSelection) {
        // PRIMARY 无条件跟着选区走；CLIPBOARD 只在"选中即复制"开着时才写。
        updatePrimarySelection();
        if (m_copyOnSelect)
            copySelection();
    }
    event->accept();
}

void TermWidget::wheelEvent(QWheelEvent *event)
{
    // angleDelta().y() 为正表示滚轮往"远离用户"的方向转(通常语义是往上滚，
    // 看更早的历史)，除以 40 大致对应 3 行/格，跟大多数应用的默认滚轮步进
    // 接近。往上滚(offset 增大)会先走进 m_scrollback，见 getCellAt() 的注释。
    const int deltaLines = event->angleDelta().y() / 40;
    if (deltaLines == 0 || m_scrollback.empty()) {
        event->ignore();
        return;
    }
    m_scrollOffset = qBound(0, m_scrollOffset + deltaLines, static_cast<int>(m_scrollback.size()));
    if (m_scrollBar) {
        m_updatingScrollBar = true;
        m_scrollBar->setValue(m_scrollOffset);
        m_updatingScrollBar = false;
    }
    update();
    event->accept();
}

void TermWidget::handleScrollBarValueChanged(int value)
{
    if (m_updatingScrollBar)
        return;
    m_scrollOffset = qBound(0, value, static_cast<int>(m_scrollback.size()));
    update();
}

void TermWidget::scrollToBottom()
{
    if (m_scrollOffset == 0)
        return;
    m_scrollOffset = 0;
    if (m_scrollBar) {
        m_updatingScrollBar = true;
        m_scrollBar->setValue(0);
        m_updatingScrollBar = false;
    }
    update();
}

void TermWidget::scrollByLines(int lines)
{
    const int maxOffset = static_cast<int>(m_scrollback.size());
    const int wanted = qBound(0, m_scrollOffset + lines, maxOffset);
    if (wanted == m_scrollOffset)
        return;
    m_scrollOffset = wanted;
    if (m_scrollBar) {
        m_updatingScrollBar = true;
        m_scrollBar->setValue(m_scrollOffset);
        m_updatingScrollBar = false;
    }
    // 滚动会让整个视口的内容都换一批，这里就是要全量重绘，跟光标那种
    // "只动一格"的情况不一样。
    update();
}

void TermWidget::updateScrollBarRange()
{
    if (!m_scrollBar)
        return;
    m_updatingScrollBar = true;
    const int maxOffset = static_cast<int>(m_scrollback.size());
    // 滚动条语义是"往上拖值越大"(0=底部/最新输出)，跟 QScrollBar 默认"值越
    // 大越往下"相反，用 inverted 系列翻过来，滑块位置才符合直觉(拖到最上面
    // = 看最老的历史)。
    m_scrollBar->setInvertedAppearance(true);
    m_scrollBar->setInvertedControls(true);
    m_scrollBar->setRange(0, maxOffset);
    m_scrollBar->setPageStep(qMax(1, m_rows));
    m_scrollOffset = qBound(0, m_scrollOffset, maxOffset);
    m_scrollBar->setValue(m_scrollOffset);
    m_updatingScrollBar = false;
}

void TermWidget::scheduleDamage(const QRect &rect)
{
    // 不直接 update()，先把脏矩形攒进 m_pendingDamage，靠两个定时器决定什么
    // 时候真正刷屏——参数和双定时器结构照抄真实终端的
    // Emulation::bufferedUpdate()(见 design/sources/qtermwidget-2.1.0/lib/
    // Emulation.cpp 里 BULK_TIMEOUT1=10 / BULK_TIMEOUT2=40)：
    //   timer1(10ms)  每次来新输出都重置——"输出停下来 10ms"才刷，安静时响应快
    //   timer2(40ms)  只在没跑的时候启动、不重置——保证输出再密集也 40ms 必刷
    //                 一次，不会一直憋着不显示
    //
    // 这一步是"读 pty"和"刷屏"解耦的关键。之前 cbDamage() 里直接 update()，
    // Qt 会在事件循环下一轮立刻处理 paintEvent，于是变成"读一批数据→画一次
    // →再读下一批"的串行交替；大段输出时渲染把读取堵住，pty 缓冲区一满，
    // shell 那边的 write() 就得阻塞等我们。实测 `time history` 在体验版要
    // 0.445s、真实终端只要 0.004s，100 倍差距就出在这里——那 0.445s 基本都是
    // bash 在等终端读数据，不是它自己执行慢。
    m_pendingDamage = m_pendingDamage.isNull() ? rect : m_pendingDamage.united(rect);
    m_flushTimer1->start(10);
    if (!m_flushTimer2->isActive())
        m_flushTimer2->start(40);
}

void TermWidget::flushDamage()
{
    m_flushTimer1->stop();
    m_flushTimer2->stop();
    if (m_pendingDamage.isNull())
        return;
    update(m_pendingDamage);
    m_pendingDamage = QRect();
}

QRect TermWidget::cursorCellRect(const VTermPos &pos) const
{
    // 光标可能落在宽字符上，宽度按 2 格算，省得再去查那一格到底宽不宽。
    return QRect(pos.col * m_cellWidth + kTextMargin, pos.row * m_cellHeight + kTextMargin, m_cellWidth * 2,
                  m_cellHeight);
}

void TermWidget::updateCursorCell(const VTermPos &pos)
{
    update(cursorCellRect(pos));
}

void TermWidget::focusInEvent(QFocusEvent *event)
{
    QWidget::focusInEvent(event);
    // 焦点变化只影响光标画不画(见 paintEvent() 里的 hasFocus() 判断)，
    // 标一格就够，不用整屏重绘。
    updateCursorCell(m_cursorPos);
}

void TermWidget::focusOutEvent(QFocusEvent *event)
{
    QWidget::focusOutEvent(event);
    updateCursorCell(m_cursorPos);
}

QSize TermWidget::sizeHint() const
{
    return QSize(m_cellWidth * 80, m_cellHeight * 24);
}

bool TermWidget::focusNextPrevChild(bool)
{
    return false;
}

void TermWidget::toggleCursorBlink()
{
    m_cursorBlinkOn = !m_cursorBlinkOn;
    // 闪烁只改光标那一格——之前这里是全量 update()，开着光标闪烁时等于每
    // 530ms 就把整屏重画一遍，白白吃掉一大块 CPU。
    updateCursorCell(m_cursorPos);
}

int TermWidget::cbDamage(VTermRect rect, void *user)
{
    // 只标记真正变化的那一块矩形脏，不是无脑 update() 整个 widget——libvterm
    // 已经精确算好了哪些格子真的变了(rect 是格子坐标，这里换算成像素)，
    // Qt 的 update(QRect) 只会把这一小块标脏，paintEvent() 也只重画这一小块
    // (见 paintEvent() 里按 event->rect() 限定行范围的改动)，没变的区域连
    // QPainter 都不会碰，直接复用 Qt 自己的 backing store。之前不管三七
    // 二十一调 update() 全量重画，是实测 history 这类命令每次都要 300-400ms
    // 且重复执行不会变快(真实终端有这类脏矩形/backing-store 优化，重复执行
    // 大部分内容没变，几乎不用重画)的根本原因。
    // 加上 kTextMargin：paintEvent() 里内容是整体平移过这个边距再画的，脏矩形
    // 也得落在同一个坐标系里，否则贴着上/左边缘的那一行会漏标一个像素。
    auto *self = static_cast<TermWidget *>(user);
    const QRect pixelRect(rect.start_col * self->m_cellWidth + kTextMargin,
                           rect.start_row * self->m_cellHeight + kTextMargin,
                           (rect.end_col - rect.start_col) * self->m_cellWidth,
                           (rect.end_row - rect.start_row) * self->m_cellHeight);
    self->scheduleDamage(pixelRect);
    return 1;
}

int TermWidget::cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    self->m_cursorPos = pos;
    self->m_cursorVisible = visible;
    // 只标记"光标离开的那一格"和"光标新落到的那一格"，不是整屏重绘。这里
    // 曾经是无参数的 update()，是实测"history 这类大段输出每次都要 200ms+
    // 且重复执行不会变快"的真正根因：输出几千行意味着光标要移动几千次，
    // 每次都把整个 widget 标脏，cbDamage() 那边辛苦算出来的精确脏矩形直接
    // 作废(Qt 合并脏区域时，只要有一次是全量的，合起来就是整屏)。
    // 光标移动也走节流——大段输出时光标每行都在动，跟正文一起攒着刷就行。
    // 新旧两格并成一个矩形一次交上去，少一半的累加调用(大段输出时光标每行
    // 都要移动，这个调用量跟行数同阶，不是小数目)。
    // 光标移动也走节流——大段输出时光标每行都在动，跟正文一起攒着刷就行。
    // 新旧两格并成一个矩形一次交上去，少一半的累加调用(大段输出时光标每行
    // 都要移动，这个调用量跟行数同阶，不是小数目)。
    self->scheduleDamage(self->cursorCellRect(oldpos).united(self->cursorCellRect(pos)));
    return 1;
}

int TermWidget::cbSettermprop(VTermProp prop, VTermValue *val, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    if (prop == VTERM_PROP_CURSORVISIBLE) {
        self->m_cursorVisible = val->boolean;
        self->updateCursorCell(self->m_cursorPos);
    } else if (prop == VTERM_PROP_ALTSCREEN) {
        // 记下有没有切到备用屏幕(vim/less/htop 这类全屏应用)——Shift+PageUp
        // 这类回滚快捷键只在非备用屏幕下自己处理，见 keyPressEvent()。
        self->m_altScreen = val->boolean;
    } else if (prop == VTERM_PROP_TITLE) {
        // VTermStringFragment 可能分片到达(initial/final 标志)，跨分片拼进
        // m_pendingTitle，final 为真时才真正确定、往上发信号——绝大多数 shell
        // 一次 OSC 0/2 转义序列就是一个完整分片，分片是极端情况，但按协议
        // 正确处理不难，顺手做了。
        if (val->string.initial)
            self->m_pendingTitle.clear();
        self->m_pendingTitle += QString::fromUtf8(val->string.str, static_cast<int>(val->string.len));
        if (val->string.final)
            emit self->titleChanged(self->m_pendingTitle);
    }
    return 1;
}

namespace
{
// OSC 3008 的转义规则（见 /etc/profile.d/80-systemd-osc-context.sh 里的
// __systemd_osc_context_escape）：反斜杠 -> \x5c，分号 -> \x3b，控制字符 -> ⍰。
// 只需要还原 \xNN 这一种形式。
QString unescapeOsc3008(const QString &value)
{
    QString out;
    out.reserve(value.size());
    for (int i = 0; i < value.size(); ++i) {
        if (value.at(i) == QLatin1Char('\\') && i + 3 < value.size() && value.at(i + 1) == QLatin1Char('x')) {
            bool ok = false;
            const int code = QStringView(value).mid(i + 2, 2).toInt(&ok, 16);
            if (ok) {
                out += QChar(code);
                i += 3;
                continue;
            }
        }
        out += value.at(i);
    }
    return out;
}
} // namespace

int TermWidget::cbOsc(int command, VTermStringFragment frag, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    // 只认这三个，别的原样丢掉——OSC 里什么都有可能来，攒下来只会白占内存。
    // 133 是 shell 集成的命令边界（iTerm2 那套语义提示符协议，VS Code 也在用）。
    if (command != 7 && command != 3008 && command != 133)
        return 0;
    if (frag.initial)
        self->m_pendingOsc.clear();
    self->m_pendingOsc += QString::fromUtf8(frag.str, static_cast<int>(frag.len));
    if (!frag.final)
        return 1;

    if (command == 133) {
        const QString payload = self->m_pendingOsc;
        // 目前只消费 D（命令结束 + 退出码）。A/B/C 是语义提示符协议里另外
        // 几个标记，暂时不对它们做任何事——注入脚本只发 D（见
        // ssh/shellintegration.h），命令文本靠 AI 上下文里的最近输出去认。
        if (payload.startsWith(QLatin1String("D"))) {
            int exitCode = -1; // 不带退出码 = 未知
            const int separator = payload.indexOf(QLatin1Char(';'));
            if (separator >= 0)
                exitCode = payload.mid(separator + 1).toInt();
            emit self->shellCommandFinished(exitCode);
        }
        return 1;
    }

    QString cwd;
    if (command == 7) {
        // OSC 7 的载荷是一个 file:// URL。主机名那一段不校验：SSH 会话里远端
        // 报的主机名跟本地当然不一样，拿它做判断只会把正确的上报也挡掉。
        //
        // 不完全依赖 QUrl：实际发这个序列的 shell 片段（包括我们自己注入的
        // 那段，见 ssh/shellintegration.h）大多是 printf "%s" "$PWD"，**不做
        // 百分号转义**，路径里有空格时就不是一个合法 URL 了。所以先按合法
        // URL 试，不成就自己从 "file://" 后面切出路径来。
        const QString payload = self->m_pendingOsc;
        if (payload.startsWith(QStringLiteral("file://"))) {
            const QUrl url(payload);
            if (url.isValid() && !url.path().isEmpty()) {
                cwd = url.path();
            } else {
                const int slash = payload.indexOf(QLatin1Char('/'), 7); // 跳过 "file://" 里的主机名
                if (slash >= 0)
                    cwd = QUrl::fromPercentEncoding(payload.mid(slash).toUtf8());
            }
        }
    } else {
        // OSC 3008 是 `key=value` 用分号连起来的一串，我们只要 cwd=。
        for (const QString &field : self->m_pendingOsc.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            if (field.startsWith(QStringLiteral("cwd=")))
                cwd = unescapeOsc3008(field.mid(4));
        }
    }
    if (!cwd.isEmpty() && cwd != self->m_workingDirectory) {
        self->m_workingDirectory = cwd;
        emit self->workingDirectoryChanged(cwd);
    }
    return 1;
}

int TermWidget::cbBell(void *)
{
    return 1;
}

int TermWidget::cbSbPushline4(int cols, const VTermScreenCell *cells, bool continuation, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    ScrollbackLine line;
    line.cells.resize(cols);
    for (int i = 0; i < cols; ++i)
        line.cells[i] = cells[i];
    // 自动换行标记跟着一起存——复制跨到历史行时同样要靠它决定要不要写换行。
    line.continuation = continuation;
    self->m_scrollback.push_back(std::move(line));
    while (static_cast<int>(self->m_scrollback.size()) > self->m_scrollbackMaxLines)
        self->m_scrollback.pop_front();
    return 1;
}

int TermWidget::cbSbPopline(int cols, VTermScreenCell *cells, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    if (self->m_scrollback.empty())
        return 0;
    const QVector<VTermScreenCell> line = std::move(self->m_scrollback.back().cells);
    self->m_scrollback.pop_back();
    const int n = qMin(cols, static_cast<int>(line.size()));
    for (int i = 0; i < n; ++i)
        cells[i] = line.at(i);
    for (int i = n; i < cols; ++i) {
        // resize 变宽、旧行数据不够长时补的这几格——用默认背景色/无属性填充
        // 即可，这是边缘情况，不值得单独设计。
        cells[i] = VTermScreenCell{};
        cells[i].width = 1;
    }
    return 1;
}


void TermWidget::leaveEvent(QEvent *event)
{
    clearHoveredLink();
    QWidget::leaveEvent(event);
}
