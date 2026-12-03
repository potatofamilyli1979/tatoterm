#pragma once

#include <functional>

#include <QWidget>

class TeamStore;
class MessageStore;
class QLabel;
class QPushButton;
class QTableWidget;

// 团队视图右栏——某一个团队的详情：头部(方块头像+名称+角色 tag+
// org·人数·创建于+描述+编辑资料/邀请成员按钮)、"待处理申请 N"条幅(只在有
// 未处理的加入申请时出现，需要 MessageStore 配合统计，见计划文档"你的
// 判断")、成员表格、底部人数+解散/退出团队。没有选中团队时整个面板是空态。
class TeamDetailPanel : public QWidget
{
    Q_OBJECT

public:
    TeamDetailPanel(TeamStore *teamStore, MessageStore *messageStore, QWidget *parent = nullptr);

public slots:
    void setTeam(const QString &teamId);

signals:
    // 点"待处理申请 N"条幅时跳转消息中心——这个面板不持有 MessageCenterDialog，
    // 交给持有它的上层(TeamView/connectionmanagerview.cpp)决定怎么打开。
    void openMessageCenterRequested();

private:
    void reload();
    void rebuildMemberTable();

    TeamStore *m_teamStore = nullptr;
    MessageStore *m_messageStore = nullptr;
    QString m_teamId;

    QWidget *m_emptyState = nullptr;
    QWidget *m_content = nullptr;

    QLabel *m_avatarLabel = nullptr;
    QLabel *m_nameLabel = nullptr;
    QLabel *m_roleTagLabel = nullptr;
    QLabel *m_metaLabel = nullptr;
    QLabel *m_descriptionLabel = nullptr;
    QWidget *m_pendingBanner = nullptr;
    QLabel *m_pendingBannerLabel = nullptr;
    QTableWidget *m_memberTable = nullptr;
    QLabel *m_footerCountLabel = nullptr;
    // 底部"解散团队/退出团队"——用真正的按钮而不是一行强调色文字：破坏性
    // 操作藏在右下角当可点文本，用户根本找不到。
    QPushButton *m_footerActionButton = nullptr;
    std::function<void()> m_footerAction;
};
