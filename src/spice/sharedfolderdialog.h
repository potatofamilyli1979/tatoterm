#pragma once

#include <QDialog>

class SpiceClient;
class QLabel;
class QLineEdit;
class QCheckBox;
class QPushButton;
class QShowEvent;

// 本地目录映射的配置窗口——选一个本地目录、决定只读还是可写，虚拟机那边
// 通过 webdav 挂载访问。从 cmcc-spice-poc 原样迁移，只碰了 include 路径。
class SharedFolderDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SharedFolderDialog(SpiceClient *client, QWidget *parent = nullptr);

protected:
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
