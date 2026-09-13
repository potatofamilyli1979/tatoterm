#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class AssistApi;
class AssistClient;
class SyncClient;
class TermWidget;

// **主人侧**（被协助的那一端）的终端共享。
//
// 职责：把本地那个 TermWidget 的字节流转给协助方、把协助方的输入按控制权注入回
// 本地终端、并把服务端广播来的 scope/control 变化落到本地输入门控上。
//
// 为什么只接终端（v1）：本地终端/SSH 的会话内容就是一条字节流，
// `TermWidget::incomingData()` 进、`sendInput()/sendRemoteInput()` 出，没有编解码
// 成本；远程桌面那一路要转画面帧 + 合成输入事件，单独一轮（设计 §7.2、§12 的 P2）。
//
// **互斥控制权**（设计 §9.2）：控制权在协助方时，主人本地输入被锁
// （`TermWidget::setLocalInputEnabled(false)`），主人的键鼠不进 pty/SSH 流；反过来
// 控制权在主人时，协助方的输入被服务端与本类同时拦住。
class AssistHost : public QObject
{
    Q_OBJECT

public:
    explicit AssistHost(SyncClient *sync, QObject *parent = nullptr);
    ~AssistHost() override;

    // 开始共享。sessionId 是服务端 AssistSession.id；token 通过 AssistApi 现取
    // （见 assistapi.h 的 fetchSessionToken），所以重连能自己换新的。
    // 跟 setTerminal() 的先后顺序无所谓：终端后挂上来时 setTerminal() 会自己
    // 补一次网格与快照（否则协助方会看到一个空屏幕，一直到他拖一下窗口）。
    void start(const QString &sessionId, const QStringList &labels);
    // 用户主动停止共享。幂等。不对外发 finished（主动停的那一方自己就知道）。
    void stop();
    bool isActive() const { return m_active; }
    QString sessionId() const { return m_sessionId; }

    // 要共享的终端。**一次只共享一个**（v1；多 tab 要在一份流里多路复用，见设计
    // §12）。传 nullptr 解除绑定，tap 会跟着断开。
    void setTerminal(TermWidget *terminal);
    TermWidget *terminal() const { return m_terminal; }

    // 主人改权限/移交控制权（走 REST，服务端再广播回两端，不自己改本地状态——
    // 单一写路径，见设计 §6.2）。
    void requestScope(const QString &scope);
    void requestControlHolder(const QString &holder);

    QString scope() const { return m_scope; }
    QString controlHolder() const { return m_holder; }
    bool peerOnline() const { return m_peerOnline; }

signals:
    void peerOnlineChanged(bool online);
    void scopeChanged(const QString &scope);
    void controlChanged(const QString &holder);
    void inputRejected(const QString &reason);
    // 会话结束（任一端结束/超时/出错）。理由 already translated。
    void finished(const QString &reason);
    void errorOccurred(const QString &message);

private:
    // 会话结束的唯一收口（主动停、对端结束、连接彻底断开三条路都走这里）。
    // endOnServer=true 时顺带告诉服务端；notifyFinished=true 时对外发 finished。
    void finishSession(const QString &reason, bool endOnServer, bool notifyFinished);
    void handleControlMessage(const QJsonObject &message);
    void handleBinary(int type, quint32 seq, const QByteArray &payload);
    void onTerminalOutput(const QByteArray &data);
    // 主人窗口尺寸变了：网格变了就重发一次 meta，让协助方跟着换。
    void onGridChanged(int cols, int rows);
    void applyInputGate();
    void sendMeta();
    // 补一屏：把主人当前可见屏幕导成 ANSI 字节流发给协助方（见 TermWidget::snapshotAnsi()）。
    void sendSnapshot();
    // 握手/对端上线时要做的事：先 meta（网格尺寸）后快照，顺序不能颠倒。
    void sendInitialState();

    SyncClient *m_sync = nullptr;
    AssistApi *m_api = nullptr;
    AssistClient *m_client = nullptr;
    TermWidget *m_terminal = nullptr;

    QString m_sessionId;
    QStringList m_labels;
    QString m_scope = QStringLiteral("view");
    QString m_holder = QStringLiteral("owner");
    bool m_active = false;
    bool m_peerOnline = false;
    // 上一次发给协助方的网格尺寸。拖动窗口时 resizeRequested 会连续触发，
    // 不能每个像素都发一条 meta——只在网格真的变了才发。
    int m_metaCols = 0;
    int m_metaRows = 0;
    // 注入协助方输入时置真，避免我们自己的注入又被 tap 当成"主人输入"转发回去
    // （终端那两条路都是 `TermWidget::outgoingData`）。
    bool m_injectingRemoteInput = false;
    // tap 连接的句柄，解除绑定时按它断开（Qt 的 disconnect(sender, signal, this,
    // nullptr) 会把本对象在该信号上的所有连接都断掉，粒度太粗）。
    QVector<QMetaObject::Connection> m_tapConnections;
};
