#pragma once

#include "app/framelessdialog.h"
#include "update/releaseinfo.h"

class QLabel;
class QProgressBar;
class QPushButton;
class UpdateInstaller;

// 升级窗口。内容全部来自服务端真实的发布信息（update/updateservice.h 查到的
// ReleaseInfo）：版本号、发布时间、大小、Markdown 更新说明、是否强制。
//
// 能在程序内安装时（UpdateInstaller::isSupported()：内置了签名公钥，且是
// AppImage 或 deb 安装）走完整流程：
//   升级 → 下载中（可取消）→ 校验签名 → 可安装（可"稍后"）→ 安装中（不可取消）
//   → 已安装、重启 ；任何一步失败 → 显示原因，可重试或改用浏览器下载。
// 不能时退回"用浏览器下载"，并说明为什么。设计稿（TatoTerm UI v2.dc.html
// "05 升级"）就是这几个状态共用一个窗口、只有底栏在变。
class UpgradeDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit UpgradeDialog(const ReleaseInfo &info, QWidget *parent = nullptr);

    // 展示升级窗口。**全应用最多一个**：已经开着就只把它提到前面，不另开一个。
    //
    // 升级窗口有三个入口——左栏升级图标(ConnectionManagerView::openUpgradeDialog)、
    // 设置·关于页的"检查更新"、消息中心系统消息上的"查看并升级"——以前三处各自
    // new 一个，同一处连点两下就是两个**几何位置完全相同**的窗口：第二个盖在第一个
    // 上面，用户看到的是"点了没反应"，窗口列表/任务栏里却有两个，关掉一个还剩一个
    // (实测确认，见 tools/unit-tests/upgrade_window.cpp)。
    static UpgradeDialog *present(const ReleaseInfo &info, QWidget *parent);

    // 当前窗口展示的是哪个版本——present() 用它判"已经开着的是不是同一版"。
    QString releaseVersion() const { return m_info.version; }

signals:
    // 点了"跳过此版本"（强制升级时没有这个按钮）。
    void skipRequested(const QString &version);

private:
    void refreshFooter();
    void handlePrimaryClicked();
    void handleSecondaryClicked();
    // 用系统浏览器打开下载地址。**打不开就返回 false 并且不关窗口**——关掉之后
    // 用户手里既没有文件也没有地址，看到的只是"点了下载，窗口没了，什么都没发生"。
    bool openDownloadInBrowser();

    ReleaseInfo m_info;
    UpdateInstaller *m_installer = nullptr; // 不能程序内安装时为空
    QString m_unsupportedReason;
    QString m_progressText;

    QProgressBar *m_progressBar = nullptr;
    QLabel *m_hintLabel = nullptr;
    QPushButton *m_secondaryButton = nullptr;
    QPushButton *m_primaryButton = nullptr;
};
