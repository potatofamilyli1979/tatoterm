#pragma once

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include "update/releaseinfo.h"

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// 检查更新。**全应用一份**（instance()）：可能同时开着几个窗口，每个窗口各查
// 一遍既浪费，又会让左栏升级图标和设置页的状态对不上。挂在 QCoreApplication
// 下，随应用析构。
//
// 服务端接口见 server/releases/api.py，公开、不要求登录——没注册账号的用户也
// 得能收到升级，尤其是强制升级。
class UpdateService : public QObject
{
    Q_OBJECT

public:
    // 当前这份程序是怎么装的，决定能不能自更新、下哪种包。
    //   AppImage     有 $APPIMAGE 环境变量——下新 AppImage 替换这个文件
    //   Deb          装在 /usr 下且 dpkg 认得 tatoterm 这个包——pkexec 调 apt
    //   WindowsInstaller  Windows 上用安装器装的（exe 旁有 Inno Setup 的 unins000.exe）——下新的
    //                setup.exe，本进程退出之后静默运行它覆盖安装
    //   Unsupported  开发构建（从 build/ 直接跑的）、Windows 便携版——能检查，不能自动安装
    enum class InstallKind { AppImage, Deb, WindowsInstaller, Unsupported };

    static UpdateService *instance();

    static InstallKind installKind();
    // 测试用：假装当前是某种安装方式（deb 那条路没法在测试机上真的装一遍 deb
    // 再从 /usr/bin 启动来测）。
    static void setInstallKindForTesting(InstallKind kind);
    static QString platformId();    // "linux-x86_64" / "windows-x86_64"
    static QString packageFormat(); // appimage / deb / exe
    static QString currentVersion();

    QString channel() const; // stable / beta
    void setChannel(const QString &channel);
    bool autoCheckEnabled() const;
    void setAutoCheckEnabled(bool enabled);
    // 跳过的版本只对**非强制**升级有效，而且只影响自动检查——用户手动点
    // "检查更新"时照样告诉他有这个版本。
    QString skippedVersion() const;
    void setSkippedVersion(const QString &version);
    void clearSkippedVersion();
    QDateTime lastCheckedAt() const;

    // 当前已知的可升级版本（已经按"跳过"过滤过）。无效 = 没有要提示的更新，
    // 左栏升级图标据此显隐。
    ReleaseInfo available() const { return m_available; }
    // 实现放在 .cpp：这里 QNetworkReply 只有前置声明，Qt 6.8 的 QPointer 比较要求完整类型
    // (Debian 13 上编译报 invalid static_cast)，Qt 6.10 起才不要求。
    bool isChecking() const;

    // userInitiated=true 是用户点了"检查更新"：结果要明确告诉用户（包括"已是
    // 最新"和失败原因），并且不理会"已跳过的版本"。
    void checkNow(bool userInitiated);
    // 启动后稍等一会儿查一次，之后每隔几小时查一次（开关关掉就都不查）。
    void startAutoChecks();

    // 升级装好之后请求重启。真正的重启在 main.cpp 里做：要跟托盘"退出"走同一套
    // 流程——有活动会话时先让用户确认，用户取消就不重启。这个服务自己拿不到
    // 窗口，也不该替用户关掉会话。
    // arguments：Windows 上 program 是新版安装器，要带静默安装的参数（见
    // UpdateInstaller::installWindowsSetup()）；其它情况是新版程序本身，不带参数。
    void requestRestart(const QString &program, const QStringList &arguments = {});

signals:
    void checkStarted(bool userInitiated);
    void updateAvailable(const ReleaseInfo &info, bool userInitiated);
    void upToDate(bool userInitiated);
    void checkFailed(const QString &message, bool userInitiated);
    void availabilityChanged(bool available);
    void restartRequested(const QString &program, const QStringList &arguments);

private:
    explicit UpdateService(QObject *parent);
    void handleReply(QNetworkReply *reply);
    void setAvailable(const ReleaseInfo &info);

    QNetworkAccessManager *m_network = nullptr;
    QTimer *m_periodic = nullptr;
    QPointer<QNetworkReply> m_pending;
    bool m_pendingUserInitiated = false;
    ReleaseInfo m_available;
};
