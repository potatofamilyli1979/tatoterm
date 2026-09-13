#pragma once

#include <QWidget>

class TrustStore;
class ProfileStore;
class CredentialStore;
class SyncClient;
class QLabel;
class QTableWidget;

// 设置 · 安全与密钥链——设计稿 8a/06。"主机指纹"
// (TrustStore::listTrustedFingerprints()/deleteTrustedFingerprint())、底部
// "清除全部凭据"(扫 ProfileStore::listProfiles() 里 credentialRef 非空的
// 连接，逐个调 CredentialStore::remove())、"保存密码与私钥口令"(全局开关，
// 见 connectiondialog.cpp)、"SSH agent 转发"(全局开关，对全部 SSH 连接生效，
// 见 sshsession.cpp——不是设计稿原文"仅单条连接"那种粒度，需要
// protocolOptions 真的被读取才能做到那么细，这一轮没做)、"打开审计日志"
// (新增 TrustStore::listAuditLogEntries()查询方法 + AuditLogDialog 只读
// 展示)都是真的接了。顶部密钥链状态卡片、"空闲多久后要求重新解锁"仍然是
// UI 占位——qtkeychain/libsecret 没有"是否已解锁"这个可查询/可强制触发的
// 概念，这个不是"没写查询方法"能解决的，底层就没有这个状态可读。
class SettingsSecurityPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsSecurityPage(TrustStore *trustStore, ProfileStore *profileStore,
                                   CredentialStore *credentialStore, SyncClient *syncClient,
                                   QWidget *parent = nullptr);

private:
    void reloadFingerprints();
    void handleDeleteFingerprint(const QString &host, quint16 port, const QString &protocol);
    void handleClearAllCredentials();

    TrustStore *m_trustStore = nullptr;
    ProfileStore *m_profileStore = nullptr;
    CredentialStore *m_credentialStore = nullptr;
    // 只为审计对话框里"远程协助"那一类：那份记录在服务端，要用它去拉。
    SyncClient *m_syncClient = nullptr;
    QTableWidget *m_table = nullptr;
    QLabel *m_countLabel = nullptr;
};
