#pragma once

#include <QWidget>
#include <QFont>
#include <QFontMetrics>

extern "C" {
#include <vterm.h>
}

class IPtyProcess;

// 验证性原型：ptyqt(跨平台 PTY) + libvterm(VT100 解析) + 自己的 QWidget 渲染，
// 目的是探路"能不能拼出一个不依赖 QTermWidget 的终端控件"，见
// docs/ARCHITECTURE.md 第 8 节、qtvt-poc/README.md。这一版只覆盖"跑起来能用"
// 的最小功能集：基本字符渲染(前景/背景色，取 24 位 RGB，不单独处理 256 色
// 索引之外的场景)、光标、键盘输入、resize——没有滚动回看、没有鼠标选区/
// 复制粘贴、没有 Sixel、没有 alternate screen 之外的花活，这些等基本管线
// 验证过了再说。
class TermWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TermWidget(QWidget *parent = nullptr);
    ~TermWidget() override;

    // shellPath 必须是绝对路径(ptyqt 的 UnixPtyProcess::startProcess() 目前
    // 就是这么写的，见 third_party/ptyqt/VENDORED.md)。
    bool start(const QString &shellPath);

    // 调试/自动化测试用——把当前屏幕内容按行导出成纯文本(每行末尾空白裁掉)，
    // 不带颜色/属性信息。用来在没有真人盯着屏幕看的情况下，程序化断言
    // "某段输出真的被正确解析并出现在了正确的位置"。
    QString debugScreenText() const;

signals:
    // shell 进程退出时发——ptyqt 的 notifier() 返回的其实就是内部那个
    // QProcess(见 third_party/ptyqt/unixptyprocess.h 的 ShellProcess)，这里
    // 转发它的 finished 信号，调用方(比如 SessionView 的具体实现)不需要
    // 知道 IPtyProcess 内部细节。
    void finished();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    QSize sizeHint() const override;
    // 不让 Qt 用 Tab/⇧Tab 做焦点遍历——QWidget::event() 默认在 keyPressEvent()
    // 之前就用 Tab/Backtab 触发 focusNextPrevChild()，一旦它返回 true 这个按键
    // 直接被吞掉，根本轮不到 keyPressEvent()(终端里 Tab 是命令补全，不该被
    // 当成 UI 焦点切换)，见 .cpp 里的实现注释。
    bool focusNextPrevChild(bool next) override;

private slots:
    void onPtyReadyRead();

private:
    void recalcGrid();
    void flushVtermOutput(); // 把 vterm_output_read() 攒出来的字节写回 pty
    void sendKeySequence(const QByteArray &bytes);

    // libvterm 回调(C 函数指针，`user` 传 this)
    static int cbDamage(VTermRect rect, void *user);
    static int cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void *user);
    static int cbSettermprop(VTermProp prop, VTermValue *val, void *user);
    static int cbBell(void *user);

    IPtyProcess *m_pty = nullptr;
    VTerm *m_vterm = nullptr;
    VTermScreen *m_vtermScreen = nullptr;

    QFont m_font;
    int m_cellWidth = 1;
    int m_cellHeight = 1;
    int m_cellAscent = 1;
    int m_cols = 80;
    int m_rows = 24;

    VTermPos m_cursorPos{0, 0};
    bool m_cursorVisible = true;
};
