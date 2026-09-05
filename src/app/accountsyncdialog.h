#pragma once

#include "app/framelessdialog.h"

class SyncClient;
class ProfileStore;
class QLineEdit;
class QCheckBox;
class QLabel;
class QPushButton;
class QProgressBar;
class QWidget;

// 账号与同步——IconRail 的账号入口打开这个对话框(见
// connectionmanager/connectionmanagerview.cpp)。未登录时是邮箱/密码表单
// (账号在网页端注册+邮箱验证，客户端只负责登录，不做注册)，登录后换成
// 头像+同步统计+"立即同步"/"退出"。不自己攒登录/同步状态机，UI 纯粹跟着
// SyncClient 的信号走(core/syncclient.h)。
class AccountSyncDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit AccountSyncDialog(SyncClient *syncClient, ProfileStore *store, QWidget *parent = nullptr);

private:
    void refreshMode();          // 未登录/已登录两种界面之间切换
    void refreshStatusText();    // 已登录界面里"上次同步"那行文字
    void refreshSyncStats();     // 已登录界面里的"连接"统计卡片
    void refreshAccountHeader(); // 已登录界面头部的头像/昵称/邮箱
    void handleLoginClicked();
    void togglePasswordVisibility();

    SyncClient *m_syncClient = nullptr;
    ProfileStore *m_store = nullptr;

    // ---- 未登录页 ----
    QWidget *m_loginPage = nullptr;
    QLineEdit *m_emailEdit = nullptr;
    QLineEdit *m_passwordEdit = nullptr;
    QPushButton *m_togglePasswordButton = nullptr;
    QCheckBox *m_rememberMeCheck = nullptr;
    QLabel *m_serverStatusDot = nullptr;
    QLabel *m_serverStatusLabel = nullptr;
    QLabel *m_loginStatusLabel = nullptr;
    QPushButton *m_loginButton = nullptr;

    // ---- 已登录页 ----
    QWidget *m_syncPage = nullptr;
    QLabel *m_avatarLabel = nullptr;
    QLabel *m_nameLabel = nullptr;
    QLabel *m_emailSubLabel = nullptr;
    QProgressBar *m_syncProgressBar = nullptr;
    QLabel *m_statsCountLabel = nullptr;
    QLabel *m_statsPendingLabel = nullptr;
    QLabel *m_syncStatusLabel = nullptr;
    QPushButton *m_syncNowButton = nullptr;
};
