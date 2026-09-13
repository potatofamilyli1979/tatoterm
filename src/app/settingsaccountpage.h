#pragma once

#include <QWidget>

class SyncClient;
class ProfileStore;
class KbDocumentStore;
class TeamStore;
class AssistApi;
class SettingsSwitch;
class QWidget;
class QLineEdit;

// 设置 · 账号与同步——设计稿 8a/08。头像/登录表单/同步统计/立即同步/退出
// 继续复用现成的 AccountSyncPanel(跟独立的"账号"弹窗共用同一份，见
// accountsyncpanel.h 的类注释，不重造一遍登录表单)；这一轮新增的是设计稿
// 原本就要求、上一轮明确缩水掉的两块：三个同步分类开关(连接与分组/知识库/
// 团队与消息，真实数量、真实生效，见 SyncClient::categoryEnabled())+
// 冲突处理 3 选 1(每次询问/以云端为准/以本机为准，见
// SyncClient::conflictPolicy())。这两块只在已登录时展示——未登录时同步
// 本来就不会发生，这两个控件没有意义，见 refreshVisibility() 的实现。
// "已同步设备"做在网页账号管理页上(server/templates/accounts/profile.html)，
// 这里只放一个打开浏览器的入口，见 .cpp 里那段注释的理由。
//
// 服务器地址那一行是 Phase 6e 补的过渡手段,不是最终形态:计划是注册正式域名
// 之后把域名写死回 syncclient.cpp 的 kDefaultServerBaseUrl,这一行到时候可以
// 直接去掉。现在做成可配置只是因为线上服务器还是 IP:端口、随时可能换。
class SettingsAccountPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsAccountPage(SyncClient *syncClient, ProfileStore *store, KbDocumentStore *kbStore,
                                  TeamStore *teamStore, QWidget *parent = nullptr);

private:
    void refreshCategoryLabels();
    void refreshVisibility();
    void applyServerUrl();
    // 把服务端的协助偏好拉下来填进两个开关（只在已登录时）。
    void refreshAssistPreferences();

    SyncClient *m_syncClient = nullptr;
    ProfileStore *m_store = nullptr;
    KbDocumentStore *m_kbStore = nullptr;
    TeamStore *m_teamStore = nullptr;
    AssistApi *m_assistApi = nullptr;

    QWidget *m_syncContentSection = nullptr;
    QWidget *m_connectionsCard = nullptr;
    QWidget *m_kbCard = nullptr;
    QWidget *m_teamsCard = nullptr;
    QLineEdit *m_serverEdit = nullptr;
    // 远程协助的两个开关（见 .cpp 里"远程协助"那一节的说明）。
    SettingsSwitch *m_allowBeingAssistedSwitch = nullptr;
    SettingsSwitch *m_allowAssistingOthersSwitch = nullptr;
    // 正在把服务端拉下来的值写进开关时置真，避免那次 setChecked() 又触发
    // toggled 把它原样写回去（多余的一轮 REST，而且会在按钮上闪一下）。
    bool m_applyingAssistPreferences = false;
};
