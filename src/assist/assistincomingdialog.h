#pragma once

#include <QJsonObject>
#include <QString>

#include "app/framelessdialog.h"

class AssistApi;
class SyncClient;
class QLabel;
class QPushButton;

// 收到协助邀请（协助方侧）：谁、哪个团队、想共享什么、给多大权限 → 接受 / 拒绝。
//
// **不给"只读接受"这个选项**：权限是主人那边定的（`requested_scope`），协助方
// 在这里改不了——服务端的 accept 也不收 scope。给一个改不了的选项只会让人以为
// "我选了只读，他就动不了了"，而实际上主人随时能把控制权交过来。真要只读，
// 主人的那个分段选择器就是在干这件事。
//
// 接受之后**不在这个类里开窗口**：开哪一个 tab、放在哪儿是 SessionWindow 的事
// （它要保证同一个会话不会开两个 tab），这里只把"接受了"和接受后的会话数据
// 发出去。带的是 accept 的返回值而不是邀请里那份：状态、权限、双方信息都以
// 接受那一刻服务端返回的为准。
class AssistIncomingDialog : public FramelessDialog
{
    Q_OBJECT

public:
    AssistIncomingDialog(SyncClient *sync, const QJsonObject &session, QWidget *parent = nullptr);

signals:
    // 接受成功。session 是 accept 返回的会话对象（含 granted_scope/control_holder）。
    void accepted(const QString &sessionId, const QJsonObject &session);

private:
    void buildUi(const QJsonObject &session);
    void showError(const QString &message);

    SyncClient *m_sync = nullptr;
    AssistApi *m_api = nullptr;
    QString m_sessionId;
    QLabel *m_hintLabel = nullptr;
    QPushButton *m_acceptButton = nullptr;
    QPushButton *m_declineButton = nullptr;
};
