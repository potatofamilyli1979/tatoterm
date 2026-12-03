#pragma once

#include <QWidget>

class SyncClient;
class ProfileStore;
class KbDocumentStore;
class QLineEdit;
class QCheckBox;
class QLabel;
class QPushButton;
class QProgressBar;

// AccountSyncDialog 原来"未登录表单 + 已登录同步统计"这块内容体，抽成独立
// QWidget——Phase 6d 的设置窗口"账号与同步"分页要在设置窗口内嵌入这一整块
// (不新画设计稿 8a 那套 4 卡片同步分类/冲突策略/设备表，这轮明确说了功能
// 不新增)，同时 AccountSyncDialog 本身还要继续作为 IconRail 账号按钮的
// 独立弹窗使用——两处需要同一份构造/刷新逻辑，抽出来避免复制 300 行。
// AccountSyncDialog 现在只是"FramelessDialog chrome + 塞一个 AccountSyncPanel
// 进 bodyLayout()"，行为跟抽取前完全一样。
class AccountSyncPanel : public QWidget
{
    Q_OBJECT

public:
    // kbStore 只为"已登录页的同步统计"服务：统计要按"连接与分组 / 知识库"分开
    // 显示各自总数与待同步条数（以前只显示连接那一个数字，用户分不清知识库
    // 到底同步了没有）。传 nullptr 时知识库那一行降级成"未启用"。
    explicit AccountSyncPanel(SyncClient *syncClient, ProfileStore *store, KbDocumentStore *kbStore,
                              QWidget *parent = nullptr);

signals:
    // 登录/未登录两套子页可见性切换后触发一次——AccountSyncDialog(独立弹窗,
    // 宽度固定、高度随内容走)拿这个信号去调 adjustSize()，跟抽取前
    // refreshMode() 末尾直接调 adjustSize() 是同一个效果；嵌进设置页(固定
    // 960×660)的那份用不上这个信号，不连接就是了。
    void modeChanged();

protected:
    // 这一页显示出来的时候顺手重新拉一遍账号资料（昵称/头像）——见实现处
    // 注释：它们是在**网页**账号管理页改的，客户端没有编辑入口。
    void showEvent(QShowEvent *event) override;

private:
    void refreshMode();          // 未登录/已登录两种界面之间切换
    void refreshStatusText();    // 已登录界面里"上次同步"那行文字
    void refreshSyncStats();     // 已登录界面里的同步统计卡片
    void refreshAccountHeader(); // 已登录界面头部的头像/昵称/邮箱
    void handleLoginClicked();
    void togglePasswordVisibility();

    SyncClient *m_syncClient = nullptr;
    ProfileStore *m_store = nullptr;
    KbDocumentStore *m_kbStore = nullptr;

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
    // 同步统计卡片：两行（连接与分组 / 知识库）× 三列（总数/已同步/待同步）。
    QLabel *m_connTotalLabel = nullptr;
    QLabel *m_connSyncedLabel = nullptr;
    QLabel *m_connPendingLabel = nullptr;
    QLabel *m_kbTotalLabel = nullptr;
    QLabel *m_kbSyncedLabel = nullptr;
    QLabel *m_kbPendingLabel = nullptr;
    QLabel *m_syncStatusLabel = nullptr;
    QPushButton *m_syncNowButton = nullptr;
};
