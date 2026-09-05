#pragma once

#include <QDialog>

#include "spice/spiceclient.h"

class QListWidget;
class QPushButton;
class QLabel;
class QShowEvent;

// USB 重定向的选择/管理窗口——列出本机当前插着的 USB 设备，选中后点
// "重定向到云电脑"，这个设备的数据流通过 usbredir 协议转发给虚拟机。
// 从 cmcc-spice-poc 原样迁移，只碰了 include 路径——GObject 细节全部
// 封装在 SpiceClient::listUsbDevices()/connectUsbDevice()/
// disconnectUsbDevice() 里，这个对话框只做纯 Qt 层面的展示。
//
// 视觉上还是深色硬编码样式，没有跟着 Industry 设计系统重新皮肤化——这是
// 有意的范围裁剪，先保证 Phase 2 协议功能可用，视觉一致性打磨留到后面。
class UsbRedirectDialog : public QDialog
{
    Q_OBJECT

public:
    explicit UsbRedirectDialog(SpiceClient *client, QWidget *parent = nullptr);

protected:
    // 部分环境下刚 show() 出来的顶层窗口会卡在"背景透明、按钮不渲染"的
    // 状态，要等一次重绘才恢复正常——见 .cpp 里这个方法实现处的注释。
    void showEvent(QShowEvent *event) override;

private slots:
    void refreshList();
    void handleConnectToggle();
    void handleSelectionChanged();
    void handleUsbError(const QString &description, const QString &message);

private:
    SpiceClient *m_client = nullptr;
    QListWidget *m_listWidget = nullptr;
    QPushButton *m_toggleButton = nullptr;
    QLabel *m_hintLabel = nullptr;
};
