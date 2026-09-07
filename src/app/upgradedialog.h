#pragma once

#include "app/framelessdialog.h"

class QLabel;
class QPushButton;
class QProgressBar;
class QTimer;
class QWidget;

// 升级——这一轮是"纯 UI + 交互壳"：没有真正的更新服务器/下载/安装,版本号、
// 更新说明都是写死的 mock 数据,下载/安装进度靠 QTimer 模拟。IconRail 的
// 升级图标只在"模拟发现新版本"时才出现/可点(见 connectionmanagerview.cpp,
// 不归这个文件管),所以这个对话框一打开就至少是 Available 态,不需要一个
// "已是最新"的内部态。
//
// 设计稿(TatoTerm UI v2.dc.html "05 升级")把 5 种状态画成同一个窗口,只有
// 底部按钮的文案/动作在变,这里用一个 UpgradeState 枚举 + refreshState()
// 照抄 AccountSyncDialog 的 refreshMode() 手法。
class UpgradeDialog : public FramelessDialog
{
    Q_OBJECT

public:
    enum class UpgradeState { Available, Downloading, Downloaded, Installing, Installed };

    explicit UpgradeDialog(QWidget *parent = nullptr);

    // 调用方(IconRail/ConnectionManagerView)据此决定"稍后"关闭后要不要把
    // 升级图标换成"已下载待安装"的样子——这个对话框自己不持久化状态。
    UpgradeState currentState() const { return m_state; }

signals:
    void skipRequested();    // 点了"跳过此版本"，即将关闭
    void restartRequested(); // 点了"重启应用"，调用方接一个真正的重启实现

private:
    void refreshState(); // 按 m_state 切换 hint 文字/进度条/按钮文案与可用性
    void handlePrimaryClicked();
    void handleSecondaryClicked();
    void startProgress(int intervalMs); // 下载/安装共用同一套 QTimer 模拟进度的写法

    UpgradeState m_state = UpgradeState::Available;
    int m_progressPercent = 0;

    QLabel *m_hintLabel = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QPushButton *m_secondaryButton = nullptr; // 跳过此版本/取消/稍后/稍后重启
    QPushButton *m_primaryButton = nullptr;   // 升级/下载中…/安装/安装中…/重启应用
    QTimer *m_progressTimer = nullptr;
};
