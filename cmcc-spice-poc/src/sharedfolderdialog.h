#pragma once

#include <QDialog>

class SpiceClient;
class QLabel;
class QLineEdit;
class QCheckBox;
class QPushButton;
class QShowEvent;

// SharedFolderDialog:本地目录映射的配置窗口——选一个本地目录,决定是否
// 只读,点"开始共享"之后虚拟机那边就能通过 webdav 挂载访问到这个目录。
// 具体实现见 SpiceClient::setSharedDirectory() 的注释,这个对话框只做纯
// Qt 层面的展示和交互。
//
// 跟 UsbRedirectDialog 不一样的地方:USB 设备是"虚拟机侧此刻能看到哪些
// 设备"这种有明确列表的东西,目录映射只有"当前共享的是哪个目录、只读
// 还是可写"这一份状态,不需要列表,界面比 USB 那个简单很多。
class SharedFolderDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SharedFolderDialog(SpiceClient *client, QWidget *parent = nullptr);

protected:
    // 跟 UsbRedirectDialog 一样的环境相关问题(背景透明、按钮要等重绘才
    // 显示),修复思路和详细注释见 usbredirectdialog.cpp 里同名方法。
    void showEvent(QShowEvent *event) override;

private slots:
    void browseForFolder();
    void applyShare();
    void stopSharing();
    void handleWebdavChannelReady(bool ready);
    void refreshStatus();

private:
    SpiceClient *m_client = nullptr;
    QLineEdit *m_pathEdit = nullptr;
    QCheckBox *m_readOnlyCheckBox = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_stopButton = nullptr;
};
