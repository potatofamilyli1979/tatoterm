#pragma once

#include <QWidget>

#include "messages/messagemodels.h"

class MessageStore;

// 消息中心一行卡片——未读态左侧 5x5 实心方块+浅 accent 底；带动作的
// Invite/Apply 未处理态嵌两个按钮(或"申请"的拒绝理由单行输入+按钮)，处理完
// 换成灰态的 resolutionText；Share/System 只读，行内嵌一个 accent 色的跳转
// 文字。跳转类交互(升级/团队详情/知识库文档)不在这里直接处理——发信号出去，
// 由持有 MessageCenterDialog 的上层(以后 connectionmanagerview.cpp 接线)
// 决定具体怎么导航，这个 widget 不需要认识 UpgradeDialog/TeamView/KB。
class MessageRowWidget : public QWidget
{
    Q_OBJECT

public:
    MessageRowWidget(const Message &message, MessageStore *store, QWidget *parent = nullptr);

signals:
    void openUpgradeRequested();
    void openTeamRequested(const QString &teamId);
    void openKbDocumentRequested();
    // 协助消息上那个"接受并加入"。**不在这里直接调 REST**：这个 widget 只认得
    // MessageStore，而"拉待处理邀请 + 开接受对话框 + 开查看 tab"需要 SyncClient
    // 与 SessionWindow，一路信号传到那一层去做（跟上面几个跳转类请求同一个套路）。
    void openAssistRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    void rebuild();

    Message m_message;
    MessageStore *m_store = nullptr;
};
