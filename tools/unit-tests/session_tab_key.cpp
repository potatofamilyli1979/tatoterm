// Tab 键不该被本地焦点链吃掉——终端 + 远程桌面(RDP/VNC/SPICE)的回归测试。
//
// 用户报的现象：在会话里按 Tab 想补全命令，焦点反而从会话里切了出去。Tab 在
// Linux 终端里极其常用(命令补全)，在远程桌面里也一样(远端 shell、远端对话框
// 里换控件)，必须原样送给会话。
//
// 关键的一点：**Tab 是在 QWidget::event() 里由 focusNextPrevChild() 消费掉的**
// ——它返回 true 时，这个按键就变成了"切换焦点"，根本走不到 keyPressEvent。
// 所以只在子类 keyPressEvent 里"不调用 QWidget::keyPressEvent"是挡不住的：那
// 行注释描述的现象是对的，但防的是另一回事(防的是 ShortcutOverride 那条路)。
// 真正的修法是覆盖 focusNextPrevChild() 让它返回 false——RemoteDisplayView
// 现在这一层做了，TermWidget 本来就是这么做的。
//
// 所以这个测试走**真实的 QWidget 焦点机制**，而不是检查源码里有没有那几行：
// 把会话控件和普通控件放进同一个窗口，按 Tab/Shift+Tab，断言焦点仍然停在会话
// 上。对照组(普通控件)必须真的被切走，否则说明这个测试环境根本切不动焦点、
// 上面的"通过"就只是假通过。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/session_tab_key.cpp /tmp/session_tab_key
//   QT_QPA_PLATFORM=offscreen /tmp/session_tab_key
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdio>

#include <vterm.h>

#include "remotedisplay/remotedisplayview.h"
#include "terminal/experimental/termwidget.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++g_failures;
}

static void sendKey(QWidget *target, int key, Qt::KeyboardModifiers modifiers)
{
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QApplication::sendEvent(target, &release);
}

// 终端会话真正发给远端的字节序列。libvterm 的按键编码是"猜错了不会报错、只是
// 悄悄发错东西"的那一类，所以这里拿 libvterm 自己实测一遍：
//   Tab        → \t
//   Shift+Tab  → CSI Z (\x1b[Z，"退到上一个字段"，vim/less/readline 都在用)
// TermWidget::keyPressEvent 里 Key_Backtab 那一支传的就是 VTERM_KEY_TAB +
// VTERM_MOD_SHIFT(libvterm 没有单独的 BACKTAB 键)。
static void checkKeySequence(VTermKey key, VTermModifier mod, const char *expected,
                             const QString &what)
{
    VTerm *vt = vterm_new(24, 80);
    QByteArray out;
    vterm_output_set_callback(
        vt, [](const char *s, size_t len, void *user) { static_cast<QByteArray *>(user)->append(s, int(len)); },
        &out);
    vterm_keyboard_key(vt, key, mod);
    const bool ok = out == QByteArray(expected);
    printf("%s %s（期望 %s，实际 %s）\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           QByteArray(expected).toHex(' ').constData(), out.toHex(' ').constData());
    if (!ok)
        ++g_failures;
    vterm_free(vt);
}

// 最小可实例化的 RemoteDisplayView：六个纯虚实现成空壳就够。测试关心的是
// 基类那一层的焦点行为，跟协议编码无关(扫描码/keysym 的合成各自有子类测不了
// 的部分，只能靠真实连接验证；这里能钉住的是"事件到底有没有走到子类")。
class ProbeView : public RemoteDisplayView
{
public:
    using RemoteDisplayView::RemoteDisplayView;

    // keyPressEvent 被调用的次数——Tab 应该真的转发出去，也就是说事件必须
    // 走到子类，而不是在基类里就被吃掉。
    int forwardedKeys() const { return m_forwardedKeys; }

    // focusNextPrevChild() 是 protected，这里开个口子直接问它两个方向的结果。
    bool probeNextPrevChild(bool next) { return focusNextPrevChild(next); }

protected:
    void sendPointerPosition(int, int, int) override {}
    void sendButtonPress(PointerButton, int) override {}
    void sendButtonRelease(PointerButton, int) override {}
    void sendWheelClick(bool, int) override {}

    void keyPressEvent(QKeyEvent *event) override
    {
        // 跟 RdpView/SpiceView/VncView 一样：转发给会话，不交回 QWidget。
        ++m_forwardedKeys;
        event->accept();
    }
    void keyReleaseEvent(QKeyEvent *event) override { event->accept(); }

private:
    int m_forwardedKeys = 0;
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);

    QWidget host;
    auto *layout = new QVBoxLayout(&host);
    auto *plain = new QCheckBox(QStringLiteral("普通控件"));
    auto *probe = new ProbeView;
    auto *plain2 = new QCheckBox(QStringLiteral("普通控件 2"));
    // 终端控件(SSH 会话和本地 shell 走的是同一个)。**不调用 start()**：测试只
    // 关心焦点这一层，不需要真的起一个 shell；keyPressEvent 开头有
    // `if (!m_vterm) return;` 兜底，没启动时按键被安静吞掉，不会崩。
    auto *term = new TermWidget;
    layout->addWidget(plain);
    layout->addWidget(probe);
    layout->addWidget(plain2);
    layout->addWidget(term);
    host.resize(600, 400);
    host.show();

    // 0) 对照组：普通控件按 Tab **必须**被切走。它要是不动，说明 offscreen 下
    //    这套窗口根本切不动焦点，后面所有"没切走"的结论都不作数。
    plain->setFocus();
    sendKey(plain, Qt::Key_Tab, Qt::NoModifier);
    check(host.focusWidget() != plain,
          QStringLiteral("对照 · 普通控件按 Tab 确实会切走焦点(证明测试环境能切焦点)"));

    // 1) 远程桌面(RDP/VNC/SPICE 共用 RemoteDisplayView 这一层的实现)：Tab 不
    //    切走焦点，而且要真的转发给会话。
    probe->setFocus();
    int before = probe->forwardedKeys();
    sendKey(probe, Qt::Key_Tab, Qt::NoModifier);
    check(host.focusWidget() == probe,
          QStringLiteral("远程桌面 · Tab 不把焦点从会话里切走"));
    check(probe->forwardedKeys() == before + 1,
          QStringLiteral("远程桌面 · Tab 转发给了会话(事件走到了 keyPressEvent)"));

    check(!probe->probeNextPrevChild(true) && !probe->probeNextPrevChild(false),
          QStringLiteral("远程桌面 · focusNextPrevChild 两个方向都返回 false"));

    // 2) Shift+Tab：Qt 把它归一成 Key_Backtab，同样不能切走。子类要拿这个键
    //    合成"Shift 按下 + Tab"(扫描码协议)或直接发 ISO_Left_Tab(keysym 协议)，
    //    前提也是事件得先走到子类。
    before = probe->forwardedKeys();
    sendKey(probe, Qt::Key_Backtab, Qt::NoModifier);
    check(host.focusWidget() == probe,
          QStringLiteral("远程桌面 · Shift+Tab 也不把焦点切走"));
    check(probe->forwardedKeys() == before + 1,
          QStringLiteral("远程桌面 · Shift+Tab 转发给了会话"));

    // 3) 终端(SSH / 本地 shell)：同样两个方向都不切走。
    term->setFocus();
    sendKey(term, Qt::Key_Tab, Qt::NoModifier);
    check(host.focusWidget() == term,
          QStringLiteral("终端 · Tab 不把焦点从会话里切走"));
    sendKey(term, Qt::Key_Backtab, Qt::NoModifier);
    check(host.focusWidget() == term,
          QStringLiteral("终端 · Shift+Tab 也不把焦点切走"));

    // 4) 终端发出去的字节序列。焦点没被切走只是前提，还得发对东西——Shift+Tab
    //    如果在远端变成了裸 Tab，用户在 vim 里按 Shift+Tab 会往前跳而不是缩进。
    checkKeySequence(VTERM_KEY_TAB, VTERM_MOD_NONE, "\t",
                     QStringLiteral("终端 · Tab 编码成 \\t"));
    checkKeySequence(VTERM_KEY_TAB, VTERM_MOD_SHIFT, "\x1b[Z",
                     QStringLiteral("终端 · Shift+Tab 编码成 CSI Z（不是裸 Tab）"));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}