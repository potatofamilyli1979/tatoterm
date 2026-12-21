#pragma once

#include <QElapsedTimer>
#include <QPoint>
#include <QStringList>

#include "core/sessionrecorder.h"
#include "core/sessionview.h"

class QLabel;
class QLineEdit;
class QTimer;
class QTabWidget;
class TermWidget;
class AiPanel;
class CredentialStore;
class SnippetStore;
struct Snippet;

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
    // 命令片段：由 SessionWindow 在会话创建时注入（全局共用一个 store）。
    void setSnippetStore(SnippetStore *store) { m_snippetStore = store; }
    bool supportsCommandInsertion() const override { return true; }
    bool insertCommandText(const QString &text) override;

signals:
    // 右键「命令片段 ▸ 管理…」。由 SessionWindow 打开管理窗口（那里同时
    // 知道知识库和新会话，终端自己不该去碰这些）。
    void manageSnippetsRequested();

public:
    // credentials 用来读 AI 服务的 API key；传 nullptr 的会话（比如远程协助
    // 的查看端）不挂 AI 面板。
    explicit TerminalSessionBase(CredentialStore *credentials, QWidget *parent = nullptr);
    ~TerminalSessionBase() override;

    QString tabTitle() const override { return m_title; }
    ConnectionState state() const override { return m_state; }

    // 远程协助：终端是 v1 唯一可共享的内容（见 core/sessionview.h 里那两个
    // 方法的说明）。本地终端与 SSH 都算——SSH 那个字节流在本地就是一个
    // TermWidget，共享它跟共享本地终端是同一条路。
    TermWidget *shareableTerminal() const override { return m_term; }
    bool canBeShared() const override { return m_term != nullptr; }

    bool hasSidePanel() const override { return m_sidePanel != nullptr; }
    // "远程文件"那一页存在吗（SSH 才有）。状态栏那个按钮只看这个，不看
    // 整个抽屉是否可用——本地终端也有抽屉（AI），但没有文件页。
    bool hasFilePanel() const override { return m_fileTabIndex >= 0; }
    bool sidePanelVisible() const override;
    void setSidePanelVisible(bool visible) override;
    bool supportsAssistant() const override { return m_aiPanel != nullptr; }
    bool supportsRecording() const override { return true; }
    bool isRecording() const override;
    void toggleRecording() override;
    bool assistantVisible() const override;
    void setAssistantVisible(bool visible) override;
    int lastCommandExitCode() const override { return m_lastExitCode; }
    void askAssistant(const QString &prefill) override;

    // AI 工具调用（P1-8）：在目标机上执行一条只读命令。SSH 会话用一条新
    // exec 连接；本地/远程桌面默认不支持。done 一定会在 GUI 线程回调。
    using AssistantToolDone = std::function<void(bool ok, int exitCode, const QString &output)>;
    virtual bool runAssistantTool(const QString &command, AssistantToolDone done);

protected:
    CredentialStore *credentialStore() const { return m_credentials; }

    bool eventFilter(QObject *watched, QEvent *event) override;

    void startRecording();
    void stopRecording(bool notify);
    // 录制 metadata 里的"目标"：SSH 覆盖成 user@host:port，本地就是 tab 标题。
    virtual QString recordingTarget() const { return tabTitle(); }

    // 派生类在构造末尾调用：给 AI 面板注入在目标机上执行只读工具的能力。
    // 只有真的支持（SSH）才调；本地终端不调，面板不会向模型展示工具协议。
    void enableAssistantTools();

    // 本地会话注入 shell 集成脚本需要往终端写字节；SSH 走自己的 worker，不用这个。
    TermWidget *terminalWidget() const { return m_term; }

    struct LaunchParams
    {
        QString program;
        // shell 的起始工作目录。空表示用 pty 后端的默认值——Unix 后端是用户
        // 家目录。本地终端显式传 QDir::homePath()：以前 ptyqt 内部写死了
        // applicationDirPath()，从 .desktop 启动时会停在 /usr/bin，见
        // experimental/ptyqt/VENDORED.md 的本地修改一节。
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

    // 右侧抽屉的页签：SSH 是 [远程文件][AI 助手]，本地终端只有 [AI 助手]。
    // filePanel=true 的那一页记作"文件页"，状态栏的「远程文件」按钮控制它。
    void addSidePanelTab(QWidget *page, const QString &title, bool filePanel = false);
    // 插到指定位置（SSH 要把文件页插到 AI 前面）。
    void insertSidePanelTab(int index, QWidget *page, const QString &title, bool filePanel = false);
    // AI 上下文里的"目标环境"一行（SSH 由探测结果填，本地由调用方填）。
    void setAssistantNote(const QString &note);
    // 面板放在终端的左边还是右边。设计稿 9a "02 分栏" 要求可换——习惯不同，
    // 有人要文件树在左（跟文件管理器一致），有人要在右（终端左对齐不动）。
    // 存 QSettings 的 ssh/filePanelSide，下次开会话记得住。
    void setSidePanelOnLeft(bool onLeft);
    bool sidePanelOnLeft() const { return m_sidePanelOnLeft; }

    // 子类往终端右键菜单尾部追加自己的条目(SSH 加「远程文件管理」)。默认什么
    // 都不加。菜单本身由基类构建——复制/粘贴/保存到知识库这几项所有终端会话
    // 都要有，不该让子类重写整个菜单再抄一遍。
    virtual void appendContextMenuActions(class QMenu *menu) { Q_UNUSED(menu); }

    // tab 标题要不要跟着**终端自己**的标题走（shell 通过 OSC 0/2 设的窗口
    // 标题）。本地终端需要——那是 "user@host: ~/dir"，跟着 cd 变，有信息量；
    // SSH 不要——远端标题通常是 "root@VM-0-17-ubuntu"，几台机器长得一模一样，
    // 反而认不出这个 tab 连的是哪一条连接。SSH 关掉之后标题固定为连接名
    // （SshConnectParams::displayName，见 SshSession 的构造函数）。
    virtual bool usesShellTitle() const { return true; }

    // 会话结束时要不要自动把 tab 摘掉。默认 true（本地终端：敲 exit 关 tab
    // 符合直觉）。SSH 关掉它——认证失败之类的报错只会在画面上出现一下，tab
    // 立刻被摘掉的话用户根本看不清发生了什么（实测遇到过"输入密码后窗口消失"
    // 这个 bug）。关掉之后画面停在最后一屏，下方浮出"会话已结束 + 重连/关闭"
    // 那条提示，见 handleFinished()。
    void setAutoCloseTabOnFinish(bool autoClose) { m_autoCloseTabOnFinish = autoClose; }
    // 供子类在传输层断开时调用（SSH 走这条；本地终端由 TermWidget 的
    // finished 信号自动触发）。
    void notifySessionFinished();

    // 会话结束提示条（贴着终端下方那条窄条，默认隐藏）上的文案与「重连」按钮。
    // 默认就是原来那一套（"会话已结束" + 显示重连按钮），SSH 不用管它。
    // 远程协助的查看会话拿它改成"协助已结束：<原因>"并隐藏重连按钮——那条会话
    // 是主人发起的，协助方"重连"没有意义（服务端那边已经结束了，重新取凭据只会
    // 被拒一次），留一个按不动的按钮比没有按钮更糟。
    void setEndedBar(const QString &text, bool showReconnect);
    // 把结束提示条收回（重连开始时调）：藏起来，并允许下一次
    // notifySessionFinished() 再把它显示出来（那条路只处理第一次触发，
    // 不复位的话第二次结束时它就不出现了）。startExternalStream() 与
    // configureAndStart() 开头也走它，三处行为一致。
    void resetEndedBar();

private slots:
    void handleTitleChanged(const QString &title);
    void showContextMenu(const QPoint &pos);

private:
    // 抽屉整体显隐（不关心当前是哪一页）。
    void setSidePanelShown(bool shown);
    void ensureSideTabs();
    QString assistantContext() const;
    void insertAssistantCommand(const QString &command);
    // 右键菜单里选中一条片段之后：填变量 → 渲染 → 只写进输入行。
    void insertSnippet(const Snippet &snippet);
    // 创建一个 panel 并把它作为抽屉的唯一页面（ensureSideTabs 用）。
    void setSidePanel(QWidget *panel);

    void handleFinished();
    void setTitleInternal(const QString &title);
    void buildUi();
    void applySplitterSizes();
    void checkInteractivePrompt();

    class QSplitter *m_splitter = nullptr;
    QWidget *m_sidePanel = nullptr;      // 实际是 QTabWidget（抽屉）
    class QTabWidget *m_sideTabs = nullptr;
    class AiPanel *m_aiPanel = nullptr;
    int m_fileTabIndex = -1;
    int m_aiTabIndex = -1;
    QString m_assistantNote;
    int m_lastExitCode = 0;
    QElapsedTimer m_commandTimer;
    bool m_commandRunning = false;
    QTimer *m_promptTimer = nullptr;
    QString m_recentOutput;
    QString m_promptNotified;
    CredentialStore *m_credentials = nullptr;
    SessionRecorder m_recorder;
    bool m_recordingWarningShown = false;
    bool m_sidePanelOnLeft = false;
    // 面板宽度。设计稿默认 340、可拖 260–560。存成员而不是每次去问
    // m_sidePanel->width()：setSidePanel() 是在构造函数里调的，那时候窗口还
    // 没布局过，问到的宽度是没意义的值——照那个值去 setSizes()，面板放右边
    // 恰好是 340、放左边却变成 260，全看 splitter 那一刻怎么分配。
    int m_sidePanelWidth = 340;

    QWidget *m_endedBar = nullptr;
    QLabel *m_endedLabel = nullptr;
    // 结束提示条上的「重连」。存成员是为了让 setEndedBar() 能把它藏起来
    // （远程协助的查看会话用），不是每次都去找 child。
    class QPushButton *m_reconnectButton = nullptr;

    TermWidget *m_term = nullptr;
    SnippetStore *m_snippetStore = nullptr;

    // 终端内查找（Ctrl+F）的浮动条。
    QWidget *m_findBar = nullptr;
    QLineEdit *m_findEdit = nullptr;
    void buildFindBar();
    void notifyCommandFinished(int exitCode, qint64 elapsedMs);
    void showFindBar();
    void hideFindBar();
    void repositionFindBar();
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title;
    bool m_autoCloseTabOnFinish = true;
    bool m_finishHandled = false;
};
