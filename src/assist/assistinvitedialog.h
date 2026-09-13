#pragma once

#include <QJsonObject>
#include <QString>

#include "app/framelessdialog.h"

class AssistApi;
class SyncClient;
class TeamStore;
class QComboBox;
class QLabel;
class QPushButton;
class QWidget;

// 发起协助（主人侧）：选团队 → 选成员 → 选权限 → 发邀请 → 等对方接受。
//
// 两个刻意的取舍：
//   * **没有"是否录制"勾选框**：录制是 P3（见 docs/REMOTE_ASSIST.md §10），现在
//     放一个勾选框上去是骗人——用户勾了，什么也不会发生。
//   * **共享内容不让选**：v1 只共享**一个**终端（多 tab 要在一份流里多路复用，
//     见 §12），所以这里只把它显示出来供确认，不做一个只能勾一个的复选框列表。
//     等真做多 tab 共享时再把它变成列表。
//
// REST 调用（发邀请 / 撤销）在本类里做，因为它要即时反馈错误（"对方不允许协助
// 他人"这种服务端才判得出来的原因必须显示给人看）；但**接受事件不走本类**——
// 那是通知口的事，由 AssistInviteController 收到后调 markAccepted()。
class AssistInviteDialog : public FramelessDialog
{
    Q_OBJECT

public:
    AssistInviteDialog(TeamStore *teams, SyncClient *sync, const QString &targetLabel,
                        QWidget *parent = nullptr);

    QString sessionId() const { return m_sessionId; }
    QString scope() const { return m_scope; }

signals:
    // 邀请已发到服务端（还没被接受）。SessionWindow 据此记住"在等哪一条"，
    // 并通过 AssistHost 之外的路径更新界面（"等待对方接受…"）。
    void inviteSent(const QString &sessionId, const QString &scope);
    // 用户撤销了还没被接受的邀请（点了"取消邀请"或直接关了窗口）。
    void cancelled(const QString &sessionId);

public slots:
    // 对方接受了。等待状态下把窗口关掉，调用方接着去启动 AssistHost。
    void markAccepted();
    // 对方拒绝了（或邀请超时被服务端作废）。
    void markDeclined();

protected:
    // Esc/关闭按钮走这里：还停在"等待接受"的话要顺手把邀请撤掉，不能让它挂在
    // 服务端——对方界面上会一直有一个"要不要接受"的框。
    void reject() override;

private:
    void buildUi(const QString &targetLabel);
    void refreshMembers();
    void sendInvite();
    void showWaitingState();
    void showError(const QString &message);

    TeamStore *m_teams = nullptr;
    SyncClient *m_sync = nullptr;
    AssistApi *m_api = nullptr;

    QComboBox *m_teamCombo = nullptr;
    QComboBox *m_memberCombo = nullptr;
    QWidget *m_scopeSegmented = nullptr;
    QLabel *m_hintLabel = nullptr;
    QPushButton *m_sendButton = nullptr;
    QPushButton *m_cancelButton = nullptr;
    QWidget *m_formWidget = nullptr;

    QString m_targetLabel;
    QString m_scope = QStringLiteral("view");
    // 已经发出去、还没被接受的会话。非空时关窗口要先撤销它。
    QString m_sessionId;
};
