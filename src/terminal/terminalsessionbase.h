#pragma once

#include <QPoint>
class QLabel;
#include <QTimer>
#include <QStringList>

#include "core/sessionview.h"

class QTermWidget;

// LocalTerminalSession 和 SshSession 共用的部分——两者都是"包一个
// QTermWidget，起一个子进程"，区别只在子进程是本地 shell 还是
// `ssh ...`。子类在自己的构造函数里组好 LaunchParams 调
// configureAndStart()，其余(信号接线、粘贴确认、配色、tab 关闭时机)全部
// 在这里统一处理，不用每个协议各写一遍。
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
        QStringList args;
        QString workingDirectory; // 空表示不显式设置，用 QTermWidget 默认值
        QString initialTitle;
    };

    void configureAndStart(const LaunchParams &params);
    void setState(ConnectionState state);
    QTermWidget *termWidget() const { return m_term; }

    // 子进程退出时要不要自动把 tab 摘掉。默认 true(本地终端：敲 exit
    // 关 tab 是符合直觉的行为)。SshSession 会调这个方法关掉自动关闭——
    // ssh 认证失败之类的报错只会在终端画面上出现一下，tab 立刻被摘掉的话
    // 用户根本看不清发生了什么(这正是实测遇到的"输入密码后窗口消失"那个
    // bug的根因)。关闭自动关闭之后 tab 和画面都留着，用户看完报错自己
    // 手动关(点 × 或 Ctrl+⇧+W)。
    void setAutoCloseTabOnFinish(bool autoClose) { m_autoCloseTabOnFinish = autoClose; }

private slots:
    void handleFinished();
    void handleTitleChanged();
    // 右键菜单——本地终端/SSH 共用，见设计稿 6a/03"终端右键菜单"：有选区/
    // 无选区两套条目，"保存到知识库"/"加入现有知识库"/"打开知识库"通过
    // core/sessionview.h 新增的三个信号往上传，具体切知识库视图/建文档是
    // ConnectionManagerView 的事，这里不知道也不需要知道。
    void showContextMenu(const QPoint &pos);

private:
    void setTitleInternal(const QString &title);
    // 装在 m_term 上，抢在 QTermWidget 自己的按键处理之前拦截"复制"/"粘贴"
    // 这两个动作——QTermWidget 的复制/粘贴键位是编译后库代码里处理的，没有
    // 任何头文件暴露的 API 能改，唯一能让它们变成可改快捷键的办法就是在
    // 事件到达 QTermWidget 内部处理之前先拦下来，见 shortcutregistry.h 和
    // .cpp 里的说明。
    bool eventFilter(QObject *watched, QEvent *event) override;

    // 子进程退出检测。**不能**只靠 QTermWidget::finished()——我们设了
    // setAutoClose(false)(为了让 ssh 的报错留在最后一屏上，见
    // configureAndStart() 附近的注释)，而 QTermWidget 内部
    // Session::done() 在 _autoClose 为 false 时是直接 return 的，
    // 根本走不到 emit finished()。实测过(两种配置各跑一遍)：
    //     setAutoClose(true)  -> finished(): 是，但退出后画面被清空
    //     setAutoClose(false) -> finished(): 否，画面保留
    // 也就是说这两件事在 QTermWidget 里是绑死的，只能二选一。所以画面照旧
    // 保留，退出这件事改成自己轮询 getShellPID()——实测子进程退出后它会变成
    // 0，而画面内容不受影响。
    //
    // 这个漏洞的实际后果：SSH 断线后 tab 一直显示"已连接"，本地终端敲 exit
    // 之后 tab 也不会关(handleFinished() 从来没被调用过)。
    QTimer *m_exitPoll = nullptr;
    // 见过一次有效 pid 之后才开始判"退出"——刚 start 完的那一瞬间 pid 可能
    // 还没就绪，不设这个门闩会在启动瞬间被误判成"已经退出了"。
    bool m_sawLivePid = false;
    void pollShellExit();

    QWidget *m_endedBar = nullptr;
    QLabel *m_endedLabel = nullptr;

    QTermWidget *m_term = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    bool m_autoCloseTabOnFinish = true;
};
