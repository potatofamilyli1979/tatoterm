#pragma once

#include "app/framelessdialog.h"

class SyncClient;
class ProfileStore;
class KbDocumentStore;

// 账号与同步——IconRail 的账号入口打开这个对话框(见
// connectionmanager/connectionmanagerview.cpp)。实际的登录表单/同步统计
// 内容全部在 AccountSyncPanel(app/accountsyncpanel.h)里——这个类现在只是
// FramelessDialog chrome + 把 AccountSyncPanel 塞进 bodyLayout()，内容体跟
// 设置窗口"账号与同步"分页(app/settingsaccountpage.h)共用同一份，见
// accountsyncpanel.h 顶部注释。
class AccountSyncDialog : public FramelessDialog
{
    Q_OBJECT

public:
    // kbStore 转给 AccountSyncPanel，用于"连接 / 知识库"分开显示同步条数。
    explicit AccountSyncDialog(SyncClient *syncClient, ProfileStore *store, KbDocumentStore *kbStore,
                               QWidget *parent = nullptr);
};
