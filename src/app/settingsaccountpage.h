#pragma once

#include <QWidget>

class SyncClient;
class ProfileStore;
class KbDocumentStore;
class TeamStore;
class QWidget;

// 设置 · 账号与同步——设计稿 8a/08。头像/登录表单/同步统计/立即同步/退出
// 继续复用现成的 AccountSyncPanel(跟独立的"账号"弹窗共用同一份，见
// accountsyncpanel.h 的类注释，不重造一遍登录表单)；这一轮新增的是设计稿
// 原本就要求、上一轮明确缩水掉的两块：三个同步分类开关(连接与分组/知识库/
// 团队与消息，真实数量、真实生效，见 SyncClient::categoryEnabled())+
// 冲突处理 3 选 1(每次询问/以云端为准/以本机为准，见
// SyncClient::conflictPolicy())。这两块只在已登录时展示——未登录时同步
// 本来就不会发生，这两个控件没有意义，见 refreshVisibility() 的实现。
// "已登录设备表"这一轮不做，没有设备追踪的服务端能力，见
// docs/ARCHITECTURE.md 这一轮的取舍说明。
class SettingsAccountPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsAccountPage(SyncClient *syncClient, ProfileStore *store, KbDocumentStore *kbStore,
                                  TeamStore *teamStore, QWidget *parent = nullptr);

private:
    void refreshCategoryLabels();
    void refreshVisibility();

    SyncClient *m_syncClient = nullptr;
    ProfileStore *m_store = nullptr;
    KbDocumentStore *m_kbStore = nullptr;
    TeamStore *m_teamStore = nullptr;

    QWidget *m_syncContentSection = nullptr;
    QWidget *m_connectionsCard = nullptr;
    QWidget *m_kbCard = nullptr;
    QWidget *m_teamsCard = nullptr;
};
