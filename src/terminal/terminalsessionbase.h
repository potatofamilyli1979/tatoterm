#pragma once

#include <QPoint>
#include <QStringList>

#include "core/sessionview.h"

class QLabel;
class TermWidget;

// LocalTerminalSession 和 SshSession 共用的部分。
//
// **终端控件是 TermWidget**（ptyqt + libvterm + 自绘，见
// terminal/experimental/termwidget.h），不再是 QTermWidget。换掉的原因有两层：
//
//   1. QTermWidget 把 openpty() 写死在实现里，没法往 Windows 移。
//   2. SSH 改走 libssh 之后需要"用外部字节流驱动终端"，而 QTermWidget 的
//      startTerminalTeletype() 只实现了出向（用户敲的键送出来），**入向没有
//      任何公开入口**——内部的 Session/Pty 全藏在私有的 m_impl 后面。
//
// 两种会话的接法不一样：
//   - 本地终端：configureAndStart()，TermWidget 自己起一个 pty 跑 shell。
//   - SSH：startExternalStream()，TermWidget 不建 pty，字节流由 SshWorker
//     从 libssh 那边喂进来（SSH 本来就是一条字节流，中间再垫一个本地 pty
//     是原来"spawn ssh 接到 pty 上"那套的多余环节）。
//
// 字体、配色、光标形状与闪烁、回滚行数、选中即复制、粘贴确认与尾随换行裁剪、
// IME、鼠标选区、复制/粘贴快捷键——这些 TermWidget 自己全部处理了（它直接读
// 同一套 QSettings 键），这个基类不再逐项转发，只管会话层面的事：状态机、
// 标题、结束提示与重连、右键菜单里的知识库入口。
class TerminalSessionBase : public SessionView
{
    Q_OBJECT

public:
    explicit TerminalSessionBase(QWidget *parent = nullptr);

    QString tabTitle() const override { return m_title; }
    ConnectionState state() const override { return m_state; }

protected:
    struct LaunchParams
    {
        QString program;
        // 工作目录。ptyqt 的 UnixPtyProcess 目前固定在用户家目录起进程
        // （见 experimental/ptyqt/VENDORED.md），本地终端本来也是家目录，
        // 所以这个字段现在没有实际作用，保留是为了以后 ptyqt 支持了不用改
        // 调用方签名。
        QString workingDirectory;
        QString initialTitle;
    };

    // 本地终端：起一个 pty 跑 params.program。
    void configureAndStart(const LaunchParams &params);
    // SSH：不建 pty，终端由外部字节流驱动。调用方负责把 TermWidget 的
    // outgoingData()/resizeRequested() 接到传输层，并把收到的字节
    // feedIncoming() 回来。
    void startExternalStream(const QString &initialTitle);

    void setState(ConnectionState state);
    TermWidget *termWidget() const { return m_term; }

    // 会话结束时要不要自动把 tab 摘掉。默认 true（本地终端：敲 exit 关 tab
    // 符合直觉）。SSH 关掉它——认证失败之类的报错只会在画面上出现一下，tab
    // 立刻被摘掉的话用户根本看不清发生了什么（实测遇到过"输入密码后窗口消失"
    // 这个 bug）。关掉之后画面停在最后一屏，下方浮出"会话已结束 + 重连/关闭"
    // 那条提示，见 handleFinished()。
    void setAutoCloseTabOnFinish(bool autoClose) { m_autoCloseTabOnFinish = autoClose; }
    // 供子类在传输层断开时调用（SSH 走这条；本地终端由 TermWidget 的
    // finished 信号自动触发）。
    void notifySessionFinished();

private slots:
    void handleTitleChanged(const QString &title);
    void showContextMenu(const QPoint &pos);

private:
    void handleFinished();
    void setTitleInternal(const QString &title);
    void buildUi();

    QWidget *m_endedBar = nullptr;
    QLabel *m_endedLabel = nullptr;

    TermWidget *m_term = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    bool m_autoCloseTabOnFinish = true;
    bool m_finishHandled = false;
};
