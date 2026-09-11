#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

// 设置 · 关于——设计稿 8a/07。版本号/依赖库版本走编译期宏(见 .cpp 顶部的
// 宏兜底说明)，目录跳转/复制版本信息/检查更新是这一页的真实交互。
class SettingsAboutPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsAboutPage(QWidget *parent = nullptr);

private:
    void handleCheckUpdate();
    void handleCopyVersionInfo();

    QPushButton *m_checkUpdateButton = nullptr;
    // 按钮下面那一行："正在检查…" / "已是最新版本" / "发现新版本" / 失败原因
    QLabel *m_updateStatus = nullptr;
};
