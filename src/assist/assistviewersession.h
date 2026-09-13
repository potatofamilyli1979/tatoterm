#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "terminal/terminalsessionbase.h"

class AssistApi;
class AssistClient;
class SyncClient;
class QTimer;

// **协助方侧**（"我帮别人看"的那一端）的终端查看会话。
//
// 与 AssistHost 是一对：主人那端把 TermWidget 的字节流转出来，这一端把字节流
// 喂进一个**不建 pty** 的 TermWidget（`startExternalStream()`），用户敲的键再
// 发回去。所以协助方看到的、操作的，就是主人那个终端本身，不是复刻品。
//
// 网格：主人的 `meta` 一到就 `setFixedGrid(cols, rows)`——两端渲染的是同一份
// 网格，换行位置才对得上（见 TermWidget::setFixedGrid() 的说明）。协助方这边
// 窗口改动**不会**去改主人的 pty 尺寸：网格是主人的，反过来改就把主人那屏搞乱
// 了。窗口比网格小的时候 v1 就是裁切，不做自动缩放（见 docs/REMOTE_ASSIST.md
// §13 那条，仍待办）。
//
// 互斥控制权（设计 §9.2）在这里的落点跟主人侧**故意不一样**：主人侧必须把门控
// 做进 TermWidget（本地终端的键鼠是直接写 pty 的，根本不经过任何信号，只在信号
// 层拦是拦不住的）；协助方这一端永远是外部字节流模式，所有输入都从
// `outgoingData()` 出来，所以在这一层丢弃就是完整的。这么写还多一个好处：能
// 知道"他刚才敲了但没权限"，于是能给一句明确提示，而不是让键盘看起来像坏了。
class AssistViewerSession : public TerminalSessionBase
{
    Q_OBJECT

public:
    struct Info
    {
        QString sessionId;
        // 主人的显示名（账号里的名字/邮箱前缀），用于标题与提示语。
        QString ownerName;
        QString scope = QStringLiteral("view");   // view / control
        QString holder = QStringLiteral("owner"); // owner / helper
        // 主人共享的那几个 tab 的标题（v1 只有一个），在提示语里点出来，
        // 免得协助方不知道自己在看什么。
        QStringList targetLabels;
        bool recording = false;
    };

    AssistViewerSession(SyncClient *sync, const Info &info, QWidget *parent = nullptr);
    ~AssistViewerSession() override;

    Protocol protocol() const override { return Protocol::Assist; }

    // SessionWindow 摘掉 tab 之前会调（见 core/sessionview.h 的注释）。
    // 协助会话由**任一端**结束都算结束：协助方关掉这个 tab 就该让主人那边
    // 立刻收到"协助已结束"，不然主人的界面上会一直挂着"正在被 X 协助"。
    void disconnectSession() override;

    // 协助会话不进"关窗口时保留到后台"（SessionView 默认是允许）——人已经不在
    // 窗口前了，主人那边却还显示"正在被协助"、以为随时有人会接手，比直接结束
    // 更糟。CloseSessionsDialog 会据此把这一项的勾选框强制勾上并禁用。
    bool supportsBackgroundKeepAlive() const override { return false; }

    QString extraStatus() const override { return m_statusText; }

    QString sessionId() const { return m_info.sessionId; }
    // 当前的权限与控制权。跟 AssistHost 那边对称：界面（标题/状态栏/按钮）要
    // 现算一遍才能画，不能只靠信号——切走再切回来那一段得还在。
    QString scope() const { return m_scope; }
    QString controlHolder() const { return m_holder; }
    bool peerOnline() const { return m_peerOnline; }

signals:
    void scopeChanged(const QString &scope);
    void controlChanged(const QString &holder);
    void peerOnlineChanged(bool online);
    // 无控制权时用户还在敲键——界面上给过提示了，这里再往外发一份，方便
    // 窗口层将来做更醒目的提示（状态栏那行字在切走 tab 之后看不见）。
    void inputIgnored();

private:
    void handleControlMessage(const QJsonObject &message);
    void handleBinary(int type, quint32 seq, const QByteArray &payload);
    void onLocalInput(const QByteArray &data);
    void applyScopeState(const QString &scope, const QString &holder, bool notify);
    void buildStatusText();
    // 会话结束（对端结束/被踢/连接彻底断开）统一收口到这里：关掉连接、把终端的
    // 标题改成"已结束"，让画面停在最后一屏（见 setAutoCloseTabOnFinish(false)）。
    void shutdown(const QString &reason);

    SyncClient *m_sync = nullptr;
    AssistApi *m_api = nullptr;
    AssistClient *m_client = nullptr;
    Info m_info;

    QString m_scope = QStringLiteral("view");
    QString m_holder = QStringLiteral("owner");
    bool m_active = false;
    bool m_peerOnline = false;
    bool m_sawMeta = false;
    QString m_statusText;
    // 会话已经结束（已经或正在结束）。置上之后本地输入直接丢弃——连接都没了，
    // 再往外发只会在状态栏刷出一串假的"发送失败"。
    bool m_stopped = false;
    // "你刚才敲的没权限"这句提示是**临时**的：显示 3 秒后退回常驻的那句，
    // 不然那句提示会一直挂着，看起来像会话卡住了。
    QTimer *m_hintTimer = nullptr;
    QString m_transientHint;
};
