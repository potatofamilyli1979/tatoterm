#pragma once

#include <QWidget>

class SettingsSwitch;

// 设置 · 通用——设计稿 8a/01。真正接读写生效的项：开机自动启动(写/删
// ~/.config/autostart/tatoterm.desktop，读写都在 app/autostart.h 那个模块里
// ——条目的 Exec 带 --tray，main.cpp 认这个参数决定"登录后只驻留托盘"：
// 窗口不建、上次会话也不跑，等用户首次打开主窗口才恢复，见 main.cpp 的
// ensureWindow()；该模块还负责把老版本写下的旧条目原地升级)、默认新建 tab
// 类型、关闭窗口行为
// (SessionWindow::closeEvent() 读)、启动时恢复上次会话(SessionWindow::
// restorableSessionProfileIds()/restoreSessions()，main.cpp 在 aboutToQuit/
// 启动时两头接线)、托盘左键单击(TrayIcon 读)、关闭有活动会话的窗口前确认
// (SessionWindow::closeEvent() 读，默认 true)、已跳过的版本(跟
// UpgradeDialog 共用 upgrade/skippedVersion 这个 key)。"界面语言"没有 i18n
// 基础设施、"自动检查更新"底下的 UpgradeDialog 是 Phase 9 的模拟态、没有
// 真实检查逻辑可挂——这两项继续是 UI 占位。
class SettingsGeneralPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsGeneralPage(QWidget *parent = nullptr);

private:
    void applyAutostart(bool enabled);
    void refreshAutostartFromDisk();

    SettingsSwitch *m_autostartSwitch = nullptr;
};
