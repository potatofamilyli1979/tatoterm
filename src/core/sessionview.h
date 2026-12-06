#pragma once

#include <QWidget>

#include "core/connectionstate.h"
#include "core/remoteidentity.h"

class TermWidget;

// 所有协议会话(本地终端/SSH/RDP/SPICE/VNC)的公共接口——SessionWindow 和
// TabBar 只认这个基类，不关心具体协议怎么实现。Phase 0 只有
// LocalTerminalSession 一个实现；RDP/SPICE/VNC 见 docs/ARCHITECTURE.md
// 的 Phase 2-4。
class SessionView : public QWidget
{
    Q_OBJECT

public:
    // Assist = "我作为协助方在看别人的会话"（AssistViewerSession），不是一种
    // 可以新建连接的协议，只是为了让 tab 条/状态栏能如实标出这一格是协助会话
    // ——标成 SSH 或 LOCAL 都是骗人。
    enum class Protocol { Local, Ssh, Rdp, Spice, Vnc, Assist };

    explicit SessionView(QWidget *parent = nullptr) : QWidget(parent) {}

    virtual Protocol protocol() const = 0;
    virtual QString tabTitle() const = 0;
    virtual ConnectionState state() const = 0;

    // tab/窗口关闭前是否需要用户确认——按 state() 判断，处于"活跃"状态
    // (建立中/已连接/重连中)时不能不问就关，见交互规格"关闭当前会话 tab"
    // 一条。默认实现对本地终端/SSH/RDP/SPICE/VNC 都适用(状态机是所有协议
    // 共享的同一套)，不需要每个子类各自重写；哪种"活跃"状态需要问、哪种
    // "已经断了"不需要问，统一在这一处判断，SessionWindow 不需要关心
    // 具体状态值。
    virtual bool canCloseImmediately() const
    {
        switch (state()) {
        case ConnectionState::Connecting:
        case ConnectionState::Connected:
        case ConnectionState::Reconnecting:
            return false;
        case ConnectionState::Failed:
        case ConnectionState::Closed:
            return true;
        }
        return true;
    }

    static QString protocolCode(Protocol protocol);

    // 远程协助要共享出去的内容（docs/REMOTE_ASSIST.md §7）。
    //
    // 返回**终端控件**而不是泛型 QWidget：v1 只共享终端，主人侧 AssistHost
    // 吃的就是 TermWidget 的字节流；远程桌面的画面转播（P2）会另开一个返回值，
    // 那时再抽公共基类也来得及，现在提前抽象反而看不出该抽什么。不支持的会话
    // 返回 nullptr，调用方据此把入口藏掉/说清楚。
    virtual TermWidget *shareableTerminal() const { return nullptr; }
    // 这个会话是不是有东西可以共享（SessionWindow 用它决定右键菜单里那个入口
    // 出不出现）。跟 shareableTerminal() 分开是为了将来"能共享但还没准备好"
    // （比如远程桌面还没开始收帧）这类情况不用临时返回 nullptr 骗人。
    virtual bool canBeShared() const { return false; }

    // 主动释放"键鼠抓取"——只有远程桌面协议需要真正做点什么(转发给内部
    // RemoteDisplayView::releaseCapture())，本地终端/SSH 没有这个概念，
    // 用默认空实现，SessionWindow 不用为了这一个方法单独做类型判断。
    // SessionWindow 切走一个 tab 时无条件调用旧 tab 的这个方法——见交互
    // 规格"切 tab 切走时释放抓取"一条。
    virtual void releaseCapture() {}

    // 切走 tab 时暂停画面刷新 / 切回来恢复。只有远程桌面协议真的做事——
    // 连接不断、协议照常收帧，只是不再重绘（设置页"切走 tab 时暂停渲染"）。
    // 终端会话没有这个概念，用默认空实现。
    virtual void setRenderingPaused(bool) {}
    // 顶层窗口进/出全屏。"仅全屏时抓取"那个模式需要它——进全屏时焦点可能
    // 本来就在画面上，不会再来一次 focusInEvent。
    virtual void notifyFullscreenChanged() {}

    // 主动断开协议连接——本地终端/SSH 没有这个概念(默认空实现)；
    // RDP/SPICE/VNC 覆盖成调用各自 xxxClient::disconnectFromHost()。
    //
    // 关键：SessionWindow 销毁一个会话 tab 之前【必须】先调用这个方法，
    // 不能指望"反正 XxxClient 的析构函数里也会调 disconnectFromHost()"
    // 就把这一步省掉——那条路径真的踩过坑：SpiceClient 是 SpiceSession
    // 的子 QObject，SpiceSession 析构时 QWidget::~QWidget() 的
    // deleteChildren() 会自动删除 SpiceClient，触发它的析构函数第一次
    // 调用 disconnectFromHost()；这个函数内部为了防 GObject 悬空指针，
    // 会手动 pump 一轮 GLib 主循环，而这一步可能把一个正排队等待的
    // disconnected 信号提前触发，送到这时候正在被析构、类型信息已经不
    // 完整的 SpiceSession 身上，Qt 断言失败直接 abort(gdb 抓到过真实
    // 堆栈)。disconnectFromHost() 开头有"session 已经是 nullptr 就直接
    // return"的早退检查，所以只要在对象完好时主动断开过一次，析构函数
    // 里那次自动触发的调用就是安全的空操作——这是修掉这个崩溃的正确
    // 方式，不是去改 XxxClient 内部那套防御性 pump 逻辑。
    virtual void disconnectSession() {}

    // 这个协议的键盘转发通不通 Ctrl+Alt+End(交互规格固定组合，发送
    // Ctrl+Alt+Del)——RDP/SPICE 覆盖成 true，VNC/本地终端/SSH 用默认的
    // false(VNC 没有这个组合的标准语义，见 remotedisplay/remotedisplayview.h
    // 里 handleCtrlAltDeleteKey() 的注释)。SessionWindow 拿这个来决定状态栏
    // "已抓取"提示要不要带上"Ctrl+Alt+End 发送 Ctrl+Alt+Del"这半句——对
    // Windows 系统管理员来说这是最常用的组合键之一(登录界面基本必须靠它)，
    // 值得在提示里点出来，但只在真的支持的协议上显示，不能到处都写。
    virtual bool supportsCtrlAltDelete() const { return false; }

    // 关窗口时能不能选"保留到后台继续跑"而不断开——交互规格"关窗口"一条：
    // "被勾掉的会话不断开，转为「后台保持」（仅 SSH/本地，远程桌面必须
    // 断）"。本地终端/SSH(TerminalSessionBase)用默认的 true；RDP/SPICE/VNC
    // 覆盖成 false，CloseSessionsDialog 据此把它们的勾选框强制勾上、禁用。
    virtual bool supportsBackgroundKeepAlive() const { return true; }

    // 这个会话带不带一个可开关的侧面板。目前只有 SSH 会话带(远程文件管理)，
    // 其余协议用默认的 false —— SessionWindow 据此决定状态栏最左端那个开关
    // 按钮显不显示，不需要为 SshSession 做类型判断。实现在
    // TerminalSessionBase(它持有那个 splitter)，本地终端从不挂面板，所以
    // hasSidePanel() 自然是 false。
    virtual bool hasSidePanel() const { return false; }
    virtual bool sidePanelVisible() const { return false; }
    virtual void setSidePanelVisible(bool) {}
    // 右侧抽屉里"远程文件"那一页存在吗（只有 SSH）。状态栏的「远程文件」
    // 按钮看它，而不是 hasSidePanel()——本地终端也有抽屉（AI 页）。
    virtual bool hasFilePanel() const { return false; }
    // AI 助手面板（与「远程文件」共用右侧抽屉的另一个页签）。
    virtual bool supportsAssistant() const { return false; }
    virtual bool assistantVisible() const { return false; }
    virtual void setAssistantVisible(bool) {}

    // 端口转发（本地/远程/动态 SOCKS）——只有 SSH 会话支持。配置存在连接的
    // protocol_options 里、连上自动启动；当前会话的运行态见
    // ssh/tunnelmanager.h。状态栏那个「隧道」按钮
    // 只在 supportsTunnels() 为真时出现，点了调 showTunnels()。
    virtual bool supportsTunnels() const { return false; }
    virtual int tunnelCount() const { return 0; }
    virtual void showTunnels() {}

    // 命令片段插入：只有终端类会话能接。**只写进输入行，不自动执行**。
    // 返回 false = 这个会话不支持（远程桌面/连接 tab），调用方自己决定
    // 退回复制还是提示。
    virtual bool supportsCommandInsertion() const { return false; }
    virtual bool insertCommandText(const QString &) { return false; }

    // 会话内监控（无 agent）的状态栏摘要，只有 SSH 会话有内容：
    // "CPU 12% · 内存 38% · 磁盘 61% · ↑ 1.2 KB/s ↓ 3.4 KB/s"。
    // 空 = 不显示（没连上、服务器禁止 exec、或者还没采到第二个样本）。
    virtual QString monitorText() const { return {}; }
    // 状态栏监控摘要被点击。只有 SSH 会话有监控面板；默认无操作。
    virtual void showMonitor() {}
    // 会话录制（P2-2）：终端类会话可以录 asciinema cast；远程桌面不支持。
    virtual bool supportsRecording() const { return false; }
    virtual bool isRecording() const { return false; }
    virtual void toggleRecording() {}

    // 上一条命令的退出码（shell 集成 OSC 133 上报）。0 = 没有失败信息。
    // 状态栏"命令失败 · 问 AI"那条提示用；切 tab 回来时要能恢复。
    virtual int lastCommandExitCode() const { return 0; }
    // 带着一段预填问题打开 AI 面板（不自动发送）。
    virtual void askAssistant(const QString &) {}

    // 状态栏里协议/目标之外的一段附加信息(SSH 会话用来显示"SFTP 已连接")。
    // 切 tab 时 SessionWindow 会重新取一次，所以这是个查询而不是只靠信号
    // ——只发信号的话切走再切回来那段字就没了。
    virtual QString extraStatus() const { return QString(); }

    // 正在进行的文件传输。设计稿 9a 要求**传输进度就地显示在状态栏**
    // （`↑ dist.zip · 18.4/48.2 MB` + `2.4 MB/s`），不弹独立的传输窗口。
    // percent < 0 表示没有传输在跑（总大小未知时也用 0..100 里的估算值，
    // 拿不到总大小就返回 0，不编造进度）。跟 extraStatus() 一样是查询而不是
    // 只靠信号：切走再切回来那一段得还在。
    virtual QString transferText() const { return QString(); }
    virtual int transferPercent() const { return -1; }
    // 用户点了状态栏上的取消。已经传出去的部分留在目标端——SFTP 没有事务。
    virtual void cancelTransfer() {}

    // 远程桌面（RDP/VNC/SPICE）握手/首帧之后能拿到的远端标识（证书 CN、
    // VNC desktop name、分辨率、SPICE agent 状态）。默认空——本地终端和 SSH
    // 不走这条：SSH 的系统信息在 HostFacts 里，比这个丰富得多。
    // SessionWindow 收到 remoteIdentityChanged() 后把它落进本机缓存
    // （ProfileStore::saveRemoteIdentity），详情面板的「远端标识」一节读它。
    virtual RemoteIdentity remoteIdentity() const { return {}; }

signals:
    void titleChanged(const QString &title);
    void stateChanged(ConnectionState state);
    // 会话自己决定要关闭(比如本地 shell 进程退出)，SessionWindow 收到后
    // 负责移除对应的 tab 并销毁这个 view。
    void closeRequested();
    // 会话已经结束、用户点了会话内那条提示上的"重连"。只有
    // TerminalSessionBase(本地终端/SSH)会 emit——远程桌面协议的重连语义
    // 不一样(RDP 走 FreeRDP 自己的自动重连、SPICE 按通道重建，见交互规格
    // "连接生命周期"一节)，不走这条路。
    //
    // 会话自己没法重连:重跑 ssh 命令需要原始的连接参数(密码要重新从密钥链
    // 取、跳板机要重新查 profile)，那些只有 SessionWindow 那边有，所以这里
    // 只发信号，由 SessionWindow 重新建一个会话换进同一个 tab。
    void reconnectRequested();
    // 只有远程桌面协议(RDP/SPICE/VNC)会真的发这个信号(本地终端/SSH 没有
    // "全屏"概念，永远不会 emit)——SessionWindow 统一处理"进/出全屏时隐藏
    // tab 条、锁住 tab 切换快捷键"这套逻辑，具体协议会话不需要、也没有
    // 能力知道自己是不是顶层窗口。放在这个公共基类而不是各协议自己加一个
    // 同名信号，是因为 SessionWindow 在 addSession() 里对所有会话统一接线，
    // 不用为了这一个信号单独做类型判断/特殊处理。
    void fullscreenToggleRequested();
    // 键鼠抓取状态变化——同样只有远程桌面协议会真的 emit(转发自内部
    // RemoteDisplayView::captureChanged())，本地终端/SSH 永远不会触发。
    // SessionWindow 拿这个信号驱动状态栏左侧"已抓取 · Ctrl+Alt+Enter
    // 释放"提示的显隐，见交互规格"键鼠抓取"一条。
    void captureChanged(bool captured);
    // 隧道数量变化（开了/关了/连上了）——状态栏按钮据此刷新"隧道 N"。
    void tunnelsChanged();
    // 用户在 AI 面板里点了"去设置"——SessionWindow 打开设置窗口的 AI 页。
    void assistantSettingsRequested();
    // 一条命令结束（shell 集成报了退出码）。只有终端会话会发。
    void shellCommandFinished(int exitCode);
    // 监控摘要更新（约每 2 秒一次）。SessionWindow 只给当前激活的 tab 更新
    // 状态栏，后台 tab 的数字等切过去时再查。
    void monitorChanged();
    // 录制开始/停止（path 是 cast 文件；停止时用于提示）。
    void recordingChanged(bool recording, const QString &path);
    // 远端标识有了更新（分辨率变了也算）。只有 RDP/SPICE/VNC 会 emit。
    // 不做"每次都发"——分屏/动态分辨率场景下会在同一秒里来好几次，所以
    // 各协议实现里都只在字段真的变了之后才发。
    void remoteIdentityChanged();

    // 终端右键菜单的知识库入口——只有 TerminalSessionBase(本地终端/SSH)会
    // 真的 emit，RDP/SPICE/VNC 不实现、永远不发，跟上面
    // fullscreenToggleRequested/captureChanged 反过来是同一个道理："对所有
    // 会话统一接线，具体发不发由子类自己决定"，SessionWindow::addSession()
    // 不需要为这两个信号单独做类型判断。sourceHost 用于"保存到知识库"新建
    // 文档时预填标题，content 是选中的文字，直接写进新文档正文(不再是"复制
    // 进剪贴板等用户自己粘贴"那套——新文档反正是刚建的，直接写进去，用户
    // 少一步)。"加入现有知识库"这个入口已经去掉：文档已经存在的情况下，跟
    // 普通"复制"没有实质区别，不是一个有意义的独立入口。"打开知识库"(无选区
    // 时的入口)也已经去掉——知识库本来就能从 IconRail 直接进，这里再放一个
    // 入口没有意义。
    void kbSaveNewRequested(const QString &sourceHost, const QString &content);

    // 用户在会话自己的右键菜单里点了"共享给团队成员"（远程协助）。同样只有
    // TerminalSessionBase 会真的 emit。入口放在会话自己的菜单而不是窗口工具栏：
    // 共享的对象就是**这个会话**，在它身上点比"先去工具栏点共享、再挑共享哪个
    // tab"少一步，也不会选错 tab。能不能真共享（登录了没、有没有团队、有没在
    // 共享中）由 SessionWindow 判断，信号本身只表达"用户想共享这一个"。
    void shareRequested();

    // 侧面板显隐变了(用户从终端右键菜单里开关的时候)——状态栏那个按钮要跟着
    // 同步勾选状态，三个入口指向同一个开关。
    void sidePanelVisibilityChanged(bool visible);    // extraStatus() 的内容变了，状态栏该刷新了。
    void extraStatusChanged(const QString &text);
    // transferText()/transferPercent() 变了。
    void transferStatusChanged();
};
