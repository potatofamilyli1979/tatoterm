#pragma once

#include "app/framelessdialog.h"
#include "messages/messagemodels.h"

class MessageStore;
class TeamStore;
class QLineEdit;
class QVBoxLayout;
class QLabel;
class QButtonGroup;

// 消息中心——对应设计稿(7a "04 消息中心")，720x600 固定尺寸，内容随
// MessageStore::messagesChanged() 或筛选条件变化整体重建行列表(消息条数
// 不大，用真实 widget 一行行铺比维护 model/delegate 划算，跟计划文档的
// 判断一致)。IconRail 的"消息"入口(BadgedToolButton，数字角标=未读数)是
// 这个弹窗唯一入口，见 connectionmanagerview.cpp(不在这份改动范围内)。
class MessageCenterDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit MessageCenterDialog(MessageStore *messageStore, TeamStore *teamStore, QWidget *parent = nullptr);

signals:
    // 转发自各行 MessageRowWidget 的导航请求——这个弹窗本身不认识
    // UpgradeDialog/TeamView，谁创建了 MessageCenterDialog 就由谁接上这几个
    // 信号(见 connectionmanagerview.cpp，不在本次改动范围)。
    void openUpgradeRequested();
    void switchToTeamRequested(const QString &teamId);
    void openKbDocumentRequested();
    // 协助消息上的"接受并加入"（转发自各行 MessageRowWidget）——这个弹窗不认识
    // SyncClient/SessionWindow，由持有它的 ConnectionManagerView 接上去。
    void assistAcceptRequested();

private:
    void rebuildRows();
    void updateHeader();

    MessageStore *m_messageStore = nullptr;
    TeamStore *m_teamStore = nullptr;

    QLineEdit *m_searchEdit = nullptr;
    QButtonGroup *m_filterGroup = nullptr;
    MessageCategory m_currentFilter = MessageCategory::System;
    bool m_showAll = true;

    QLabel *m_unreadLabel = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    QLabel *m_footerCountLabel = nullptr;
};
