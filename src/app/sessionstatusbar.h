#pragma once

#include <QWidget>

#include "core/connectionstate.h"

class QLabel;
class QProgressBar;
class QToolButton;

// 会话 tab 激活时贴在窗口最下面的一条状态栏——对应交互规格"连接生命周期"
// 一节"状态只在 tab 标记、状态栏、会话内提示三处表达"里的"状态栏"，以及
// "焦点与剪贴板"一节"抓取中在状态栏左侧显示「已抓取 · Ctrl+Alt+Enter
// 释放」"。切到"连接"tab 时整条隐藏(那个视图自己底部已经有一条类似的
// 提示条，见 HostListView 的 statusBar)。
//
// 规格里状态栏完整字段是"协议、目标、RTT、编码、终端尺寸或视频参数"——
// RTT 需要主动测量，FreeRDP/libvncclient/spice-client-glib 都没有现成的
// 往返时延指标可以直接读，"编码"对我们目前极简的传统 bitmap 渲染路径
// (RDPGFX 图形管线关着，见 docs/ARCHITECTURE.md Phase 4)也没有实际意义，
// 这两项先不做，不编造假数据；协议/目标/连接状态是能拿到的真实信息，先
// 把这些显示出来。
class SessionStatusBar : public QWidget
{
    Q_OBJECT

public:
    explicit SessionStatusBar(QWidget *parent = nullptr);

    // 切到"连接"tab，或者当前没有会话可显示时调用。
    void clear();
    // 切到某个会话 tab / 这个会话状态变化时调用。
    void setSessionInfo(const QString &protocolCode, const QString &target, ConnectionState state);
    // 会话窗口进入/退出全屏。全屏时状态栏必须保持隐藏——状态变化仍会调
    // setSessionInfo()，那里原来会 show() 把自己重新露出来（RDP 自动重连
    // 触发状态变化时用户实测过）。退出全屏后的显示由 SessionWindow 决定。
    void setFullscreen(bool fullscreen);
    // 键鼠抓取状态变化——只有远程桌面协议的会话会触发，本地终端/SSH 永远
    // 不会调用，一直保持隐藏。supportsCtrlAltDelete 决定提示文字要不要带
    // 上"Ctrl+Alt+End 发送 Ctrl+Alt+Del"这半句(只有 RDP/SPICE 真的支持，
    // 见 SessionView::supportsCtrlAltDelete() 的注释)。
    void setCaptureHintVisible(bool visible, bool supportsCtrlAltDelete = false);

    // 侧面板开关。设计稿 9a "01 入口" 要求这个按钮放在状态栏**最左端**、
    // 紧邻协议与目标，且**只有 SSH tab 显示**——其他会话没有侧面板，位置
    // 不该被一个永远点不动的按钮占着，所以是 hide() 而不是 setEnabled(false)。
    void setSidePanelToggle(bool available, bool checked);
    // AI 助手开关（与「远程文件」共用右侧抽屉，同一位置换页签）。
    void setAssistantToggle(bool available, bool checked);
    // 端口转发入口——只有 SSH tab 显示。count 是在监听的规则数，>0 时按钮
    // 上带数字，不打开弹窗也能看出"这条连接上有隧道在跑"。
    void setTunnelButton(bool available, int count);
    // 会话录制（P2-2）：终端类会话显示；recording 时红点 + 「录制中」。
    void setRecordingButton(bool available, bool recording);
    // 连接未就绪（Connecting/Reconnecting/Failed/Closed）时禁用左侧的
    // 远程文件/AI/隧道/录制按钮；只有真正 Connected 才恢复。SSH 断线后这些
    // 按钮继续可点只会打开一个没有连接的面板/弹窗，用户要的是先重连。
    void setSessionActionsEnabled(bool enabled);
    // 协议/目标之外的一段附加信息(SSH 的"SFTP 已连接")。空字符串 = 隐藏。
    void setExtraStatus(const QString &text);
    // 上一条命令失败（shell 集成 OSC 133 报的退出码）。0 = 隐藏。
    // 点击打开 AI 面板并预填"帮我看看"的问题。
    void setCommandFailure(int exitCode);
    // 会话内监控摘要（只有 SSH 有内容）："CPU 12% · 内存 38% · 磁盘 61% ·
    // ↑ 1.2 KB/s ↓ 3.4 KB/s"。空字符串 = 隐藏。
    void setMonitorText(const QString &text);
    // 远程协助的常驻标记："正在被 张三 协助 · 只读" / "正在协助 某某 · 可操作"。
    // 空字符串 = 隐藏。
    //
    // **单独一个控件，不挤进 setExtraStatus()**：那里是会话自己推上来的（SSH
    // 的 SFTP 状态之类），两边都往同一个 label 里写就会互相覆盖，而设计 §9.3
    // 要求协助中必须有一个常驻、不可被忽略的标记——被别的状态盖掉就不叫常驻了。
    void setAssistStatus(const QString &text);
    // 文件传输进度。percent < 0 = 没有传输，整组控件隐藏。
    void setTransfer(const QString &text, int percent);

signals:
    // 用户点了那个开关。SessionWindow 转发给当前 tab 的会话。
    void sidePanelToggled(bool visible);
    void assistantToggled(bool visible);
    void commandFailureAiRequested();
    // 用户点了「隧道」。SessionWindow 转发给当前 tab 的会话（showTunnels()）。
    void tunnelsRequested();
    // 用户点了传输那一段旁边的取消。
    void transferCancelRequested();
    // 用户点了监控摘要那一段（只有 SSH 显示）。SessionWindow 转发给当前
    // tab 的会话（showMonitor()）。
    void monitorRequested();
    // 用户点了「录制 / 录制中」。
    void recordingRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QToolButton *m_sidePanelButton = nullptr;
    QToolButton *m_aiButton = nullptr;
    QToolButton *m_tunnelButton = nullptr;
    QToolButton *m_recordButton = nullptr;
    QToolButton *m_commandFailButton = nullptr;
    QLabel *m_extraLabel = nullptr;
    QLabel *m_monitorLabel = nullptr;
    // 协助标记（见 setAssistStatus()）。用 #StatusPrimary 那套强调色，在状态栏
    // 里一眼能看见。
    QLabel *m_assistLabel = nullptr;
    QLabel *m_transferLabel = nullptr;
    QProgressBar *m_transferBar = nullptr;
    QToolButton *m_transferCancel = nullptr;
    QLabel *m_captureHint = nullptr;
    QLabel *m_infoLabel = nullptr;
    bool m_fullscreen = false;
};
