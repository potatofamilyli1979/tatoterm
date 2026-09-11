#pragma once

#include "app/framelessdialog.h"
#include "update/releaseinfo.h"

class QLabel;
class QPushButton;

// 升级窗口。内容全部来自服务端真实的发布信息（update/updateservice.h 查到的
// ReleaseInfo）：版本号、发布时间、大小、Markdown 更新说明、是否强制。
//
// 这一版的"下载"是用浏览器打开服务端的下载地址——程序内下载、验签、自动安装
// 是下一步（见 docs）。设计稿（TatoTerm UI v2.dc.html "05 升级"）画的五个
// 状态到那时再接回来，现在不留用不到的模拟状态。
class UpgradeDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit UpgradeDialog(const ReleaseInfo &info, QWidget *parent = nullptr);

signals:
    // 点了"跳过此版本"（强制升级时没有这个按钮）。
    void skipRequested(const QString &version);

private:
    void handlePrimaryClicked();

    ReleaseInfo m_info;
    QLabel *m_hintLabel = nullptr;
    QPushButton *m_secondaryButton = nullptr;
    QPushButton *m_primaryButton = nullptr;
};
