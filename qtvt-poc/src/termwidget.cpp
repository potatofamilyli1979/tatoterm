#include "termwidget.h"

#include "ptyqt.h"
#include "iptyprocess.h"

#include <QPainter>
#include <QKeyEvent>
#include <QDebug>
#include <QProcess>
#include <QProcessEnvironment>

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

QColor toQColor(VTermScreenCell cell, const VTermScreen *screen, bool foreground)
{
    VTermColor col = foreground ? cell.fg : cell.bg;
    vterm_screen_convert_color_to_rgb(screen, &col);
    return QColor(col.rgb.red, col.rgb.green, col.rgb.blue);
}
} // namespace

TermWidget::TermWidget(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::IBeamCursor);

    m_font = QFont(QStringLiteral("Monospace"));
    m_font.setStyleHint(QFont::TypeWriter);
    m_font.setPointSize(11);
    QFontMetrics fm(m_font);
    m_cellWidth = fm.horizontalAdvance(QLatin1Char('M'));
    m_cellHeight = fm.height();
    m_cellAscent = fm.ascent();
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

bool TermWidget::start(const QString &shellPath)
{
    recalcGrid();

    m_vterm = vterm_new(m_rows, m_cols);
    vterm_set_utf8(m_vterm, 1);
    m_vtermScreen = vterm_obtain_screen(m_vterm);
    vterm_screen_enable_altscreen(m_vtermScreen, 1);

    static const VTermScreenCallbacks callbacks = {
        &TermWidget::cbDamage,
        nullptr, // moverect——v1 不做局部搬移优化，交给 damage 整体重绘
        &TermWidget::cbMoveCursor,
        &TermWidget::cbSettermprop,
        &TermWidget::cbBell,
        nullptr, // resize——resize 是我们主动发起的(resizeEvent里调 vterm_set_size)，不需要反向回调
        nullptr, nullptr, nullptr, nullptr, // scrollback 相关，v1 不做
    };
    vterm_screen_set_callbacks(m_vtermScreen, &callbacks, this);
    vterm_screen_reset(m_vtermScreen, 1);

    m_pty = PtyQt::createPtyProcess(IPtyProcess::UnixPty);
    QStringList env = QProcessEnvironment::systemEnvironment().toStringList();
    if (!m_pty->startProcess(shellPath, env, static_cast<qint16>(m_cols), static_cast<qint16>(m_rows))) {
        qWarning() << "TermWidget::start failed:" << m_pty->lastError();
        return false;
    }
    connect(m_pty->notifier(), &QIODevice::readyRead, this, &TermWidget::onPtyReadyRead);
    // notifier() 返回的 QIODevice* 运行时其实是 ptyqt 内部的 QProcess 子类
    // (third_party/ptyqt/unixptyprocess.h 里的 ShellProcess)，qobject_cast
    // 拿到它才能接 finished 信号——IPtyProcess 接口本身没有暴露"进程退出"
    // 这个概念，是从它内部实现细节里"偷"出来的，Windows 后端(WinPty/ConPty)
    // 接进来的时候要确认它们的 notifier() 是不是也能这样转型，不能想当然。
    if (auto *proc = qobject_cast<QProcess *>(m_pty->notifier())) {
        connect(proc, &QProcess::finished, this, &TermWidget::finished);
    }
    return true;
}

void TermWidget::recalcGrid()
{
    m_cols = qMax(1, width() / m_cellWidth);
    m_rows = qMax(1, height() / m_cellHeight);
}

void TermWidget::onPtyReadyRead()
{
    const QByteArray data = m_pty->readAll();
    if (data.isEmpty())
        return;
    vterm_input_write(m_vterm, data.constData(), static_cast<size_t>(data.size()));
    update();
}

void TermWidget::flushVtermOutput()
{
    char buf[4096];
    size_t len;
    while ((len = vterm_output_read(m_vterm, buf, sizeof(buf))) > 0)
        m_pty->write(QByteArray(buf, static_cast<int>(len)));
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
            VTermPos pos{row, col};
            if (!vterm_screen_get_cell(m_vtermScreen, pos, &cell)) {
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

void TermWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    painter.setFont(m_font);

    if (!m_vtermScreen)
        return;

    // 按"前景色/背景色/粗体/斜体都相同的连续格子"合并成一段一次性画完，而
    // 不是每个格子单独调一次 setFont()/drawText()——QPainter 的
    // setFont()/drawText() 单字符调用开销很大(涉及字体匹配/整形)，之前逐格
    // 画法在 history 这类大段纯文本滚屏输出下实测比 QTermWidget 慢了近 10 倍
    // (200ms vs ~2s)，一行 80 个格子几乎总是同一种格式，合并成一次 drawText
    // 之后调用次数从"格子数"降到"格式变化次数"，纯文本场景基本等于"行数"。
    for (int row = 0; row < m_rows; ++row) {
        int col = 0;
        while (col < m_cols) {
            VTermScreenCell cell;
            VTermPos pos{row, col};
            if (!vterm_screen_get_cell(m_vtermScreen, pos, &cell)) {
                ++col;
                continue;
            }
            if (isContinuationCell(cell)) {
                ++col;
                continue;
            }

            const QColor bg = toQColor(cell, m_vtermScreen, false);
            const QColor fg = toQColor(cell, m_vtermScreen, true);
            const bool bold = cell.attrs.bold;
            const bool italic = cell.attrs.italic;

            const int runStartCol = col;
            QString runText = cellText(cell);
            int runWidthCells = cell.width > 0 ? cell.width : 1;
            col += runWidthCells;

            while (col < m_cols) {
                VTermScreenCell next;
                VTermPos nextPos{row, col};
                if (!vterm_screen_get_cell(m_vtermScreen, nextPos, &next))
                    break;
                if (isContinuationCell(next)) {
                    // 宽字符续格：只是把宽度记进当前这一段，不参与格式比较、
                    // 不打断 run(它的 chars[0] 是哨兵值，不是真正的字符格式)。
                    ++col;
                    ++runWidthCells;
                    continue;
                }
                if (toQColor(next, m_vtermScreen, false) != bg || toQColor(next, m_vtermScreen, true) != fg
                    || next.attrs.bold != bold || next.attrs.italic != italic)
                    break;
                runText += cellText(next);
                const int w = next.width > 0 ? next.width : 1;
                col += w;
                runWidthCells += w;
            }

            const QRect runRect(runStartCol * m_cellWidth, row * m_cellHeight, m_cellWidth * runWidthCells,
                                 m_cellHeight);
            if (bg != Qt::black)
                painter.fillRect(runRect, bg);

            if (runText.trimmed().isEmpty())
                continue; // 纯空格的一段在默认背景上什么都看不见，不用画

            painter.setPen(fg);
            if (bold || italic) {
                QFont f = m_font;
                f.setBold(bold);
                f.setItalic(italic);
                painter.setFont(f);
            } else {
                painter.setFont(m_font);
            }
            painter.drawText(runRect.x(), runRect.y() + m_cellAscent, runText);
        }
    }

    if (m_cursorVisible && hasFocus()) {
        const QRect cursorRect(m_cursorPos.col * m_cellWidth, m_cursorPos.row * m_cellHeight, m_cellWidth,
                                m_cellHeight);
        painter.fillRect(cursorRect, QColor(255, 255, 255, 120));
    }
}

bool TermWidget::focusNextPrevChild(bool)
{
    return false;
}

void TermWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    recalcGrid();
    if (m_vterm) {
        vterm_set_size(m_vterm, m_rows, m_cols);
        if (m_pty)
            m_pty->resize(static_cast<qint16>(m_cols), static_cast<qint16>(m_rows));
    }
}

void TermWidget::keyPressEvent(QKeyEvent *event)
{
    if (!m_vterm)
        return;

    VTermModifier mod = VTERM_MOD_NONE;
    if (event->modifiers() & Qt::ShiftModifier)
        mod = static_cast<VTermModifier>(mod | VTERM_MOD_SHIFT);
    if (event->modifiers() & Qt::AltModifier)
        mod = static_cast<VTermModifier>(mod | VTERM_MOD_ALT);
    if (event->modifiers() & Qt::ControlModifier)
        mod = static_cast<VTermModifier>(mod | VTERM_MOD_CTRL);

    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        vterm_keyboard_key(m_vterm, VTERM_KEY_ENTER, mod);
        break;
    case Qt::Key_Backspace:
        vterm_keyboard_key(m_vterm, VTERM_KEY_BACKSPACE, mod);
        break;
    case Qt::Key_Tab:
        vterm_keyboard_key(m_vterm, VTERM_KEY_TAB, mod);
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

void TermWidget::focusInEvent(QFocusEvent *event)
{
    QWidget::focusInEvent(event);
    update();
}

void TermWidget::focusOutEvent(QFocusEvent *event)
{
    QWidget::focusOutEvent(event);
    update();
}

QSize TermWidget::sizeHint() const
{
    return QSize(m_cellWidth * 80, m_cellHeight * 24);
}

int TermWidget::cbDamage(VTermRect, void *user)
{
    static_cast<TermWidget *>(user)->update();
    return 1;
}

int TermWidget::cbMoveCursor(VTermPos pos, VTermPos, int visible, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    self->m_cursorPos = pos;
    self->m_cursorVisible = visible;
    self->update();
    return 1;
}

int TermWidget::cbSettermprop(VTermProp prop, VTermValue *val, void *user)
{
    auto *self = static_cast<TermWidget *>(user);
    if (prop == VTERM_PROP_CURSORVISIBLE) {
        self->m_cursorVisible = val->boolean;
        self->update();
    }
    return 1;
}

int TermWidget::cbBell(void *)
{
    return 1;
}
