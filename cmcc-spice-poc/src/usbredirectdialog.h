#pragma once

#include <QDialog>

#include "spiceclient.h"

class QListWidget;
class QPushButton;
class QLabel;
class QShowEvent;

// UsbRedirectDialog:USB 重定向的选择/管理窗口——列出运行 cmcc-spice-poc
// 客户端这台物理机上当前插着的 USB 设备,用户选中之后点"重定向到云电脑",
// 这个设备的数据流就会通过 usbredir 协议转发给虚拟机,虚拟机那边看到的
// 效果跟真的给它插了一个物理 USB 设备一样(增删依赖真实硬件热插拔,虚拟机
// 侧不需要装任何驱动之外的东西——usbredir 本身会模拟出一个标准 USB
// 控制器)。
//
// 底层用的是 spice-client-glib 自带的 SpiceUsbDeviceManager,具体的
// GObject 细节全部封装在 SpiceClient::listUsbDevices()/connectUsbDevice()/
// disconnectUsbDevice() 里,这个对话框只做纯 Qt 层面的列表展示和交互,不
// 直接碰任何 spice-client-glib 的类型。
//
// 列表刷新完全靠 SpiceClient::usbDeviceListChanged() 信号驱动(插拔、连接
// 状态变化都会触发这个信号)——对话框打开时主动刷新一次拿到初始状态,之后
// 被动等信号来了再刷新即可,不需要自己起定时器轮询。
class UsbRedirectDialog : public QDialog
{
    Q_OBJECT

public:
    explicit UsbRedirectDialog(SpiceClient *client, QWidget *parent = nullptr);

protected:
    // 实测发现这个环境下刚 show() 出来的顶层窗口会卡在"背景透明、按钮
    // 不渲染"的状态,要等鼠标移动触发一次重绘才恢复正常——见 .cpp 里
    // 这个方法实现处的详细注释。
    void showEvent(QShowEvent *event) override;

private slots:
    // 重新调 SpiceClient::listUsbDevices() 拿最新列表,重建整个
    // QListWidget——列表项不多(一台电脑上插着的 USB 设备一般也就几个到
    // 十几个),没必要做增量 diff,每次整体重建逻辑最简单也最不容易出 bug。
    void refreshList();
    // 当前选中项点"连接"/"断开"按钮——按钮文字和目标动作(连接还是断开)
    // 由选中项当前的连接状态决定。
    void handleConnectToggle();
    void handleSelectionChanged();
    void handleUsbError(const QString &description, const QString &message);

private:
    SpiceClient *m_client = nullptr;
    QListWidget *m_listWidget = nullptr;
    QPushButton *m_toggleButton = nullptr;
    QLabel *m_hintLabel = nullptr;
};
