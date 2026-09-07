#pragma once

#include <QWidget>

class TeamStore;
class MessageStore;
class TeamListPanel;
class TeamDetailPanel;

// 团队主区——横向拼 TeamListPanel(左栏) + TeamDetailPanel(右栏)，对称于
// KbView 的两栏结构，IconRail 新增的"团队"入口点开这个 view(接线在
// connectionmanagerview.cpp，不在本次改动范围)。
class TeamView : public QWidget
{
    Q_OBJECT

public:
    TeamView(TeamStore *teamStore, MessageStore *messageStore, QWidget *parent = nullptr);

public slots:
    void refresh();

signals:
    // 详情面板"待处理申请 N"条幅的跳转请求，原样转发出去——TeamView 不持有
    // MessageCenterDialog，交给创建它的上层接线。
    void openMessageCenterRequested();

private:
    TeamStore *m_teamStore = nullptr;
    TeamListPanel *m_listPanel = nullptr;
    TeamDetailPanel *m_detailPanel = nullptr;
};
