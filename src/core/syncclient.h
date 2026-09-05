#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class ProfileStore;
class CredentialStore;

// 账号同步(Phase 6b)——把 ProfileStore 里的连接配置(分组/连接/标签，不含
// 密码/私钥口令)跟 server/(Django+DRF，见 docs/SERVER_ARCHITECTURE.md)之间
// 双向同步。网页端(账号管理页/论坛)走 session，这里是桌面客户端专用的
// JWT 登录 + pull/push，两套认证互不相干。
//
// 一台设备只登录一个账号，refresh token 存进系统密钥链(复用
// core/credentialstore.h 的 CredentialStore，固定 key，不用像
// ConnectionProfile::credentialRef 那样每条连接各分配一个)；access token
// 只留在内存里，进程重启后 restoreSession() 会用 refresh token 重新换一个。
class SyncClient : public QObject
{
    Q_OBJECT

public:
    SyncClient(ProfileStore *store, CredentialStore *credentials, QObject *parent = nullptr);
    ~SyncClient() override;

    // 启动时调一次：从系统密钥链读 refresh token，静默尝试续上会话(不会
    // 弹任何 UI)，读不到/换 token 失败就保持"未登录"状态，用户下次要用
    // 再手动登录。
    void restoreSession();

    // rememberMe=false 时不把 refresh token 写进系统密钥链、也不记
    // sync/email 到 QSettings——本次运行仍然能正常同步(token 留在内存里)，
    // 下次启动 restoreSession() 读不到任何痕迹，自然回到未登录。
    void login(const QString &email, const QString &password, bool rememberMe = true);
    void logout();

    bool isLoggedIn() const { return !m_refreshToken.isEmpty(); }
    QString currentEmail() const { return m_email; }
    // 登录/恢复会话后异步拉回来的昵称(GET /api/me/)，拿到之前是空——调用方
    // 该有"昵称拿不到就退回邮箱"的兜底，别假设非空。
    QString currentNickname() const { return m_nickname; }
    qint64 lastSyncedAt() const;

    // 账号窗口"在浏览器中注册"要拼 <server>/accounts/register/，不重复写
    // 一份服务器地址常量。
    QString serverBaseUrl() const;

    // 未登录页打开时探测一下服务器是否连通(账号窗口用它决定要不要禁用
    // 登录按钮)。结果通过 serverReachabilityChecked 信号回报，不阻塞调用。
    void checkServerReachable();

    // 手动触发；登录成功后内部的自动定时器也调这个。重入调用(上一次还没
    // 跑完又被点了一次/定时器撞上手动点击)会被直接忽略，不排队。
    void syncNow();

signals:
    void loginFinished(bool ok, const QString &error);
    void logoutFinished();
    void syncStarted();
    void syncFinished(bool ok, const QString &error);
    void profileUpdated(); // currentNickname() 有新值了
    void serverReachabilityChecked(bool reachable);

private:
    void refreshAccessToken(const std::function<void(bool ok)> &onDone);
    void performPull(bool isRetryAfterRefresh);
    void performPush();
    // pull 响应本身、以及 push 响应里的 conflicts 字段，形状都是
    // {"groups": [...], "tags": [...], "profiles": [...]}——落地到本地
    // 的逻辑完全一样，两处共用这一个方法。
    void applyEntitiesPayload(const QJsonObject &payload);
    void fetchProfile();
    void handleAuthFailure();
    void startAutoSyncTimer();
    void stopAutoSyncTimer();

    QNetworkAccessManager *m_network = nullptr;
    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    QTimer *m_autoSyncTimer = nullptr;

    QString m_email;
    QString m_nickname;
    QString m_accessToken;
    QString m_refreshToken;
    bool m_syncInProgress = false;
    // performPull() 从响应里记的服务端 server_time(毫秒)，push 成功后拿
    // 它写 sync/lastSyncedAt，不用本地墙钟——见 syncclient.cpp 里的注释。
    qint64 m_pendingWatermarkMs = 0;
};
