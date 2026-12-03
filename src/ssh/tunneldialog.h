#pragma once

#include "app/framelessdialog.h"

class SshTunnelManager;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTimer;

// SSH 会话里"端口转发"的设置面板——从状态栏那个「隧道」按钮打开。
//
// 为什么是弹窗而不是连接设置里的常驻项：这些规则只对**当前这条连接**有效，
// 关掉 tab 就没了（产品决定，见 SshTunnelManager 的类注释）。所以它属于
// "会话进行中随时可以做的事"，跟 SFTP 面板一样，不该写进 profile。
//
// 非模态：配置隧道的时候终端还能继续用；关掉弹窗隧道继续跑，再点按钮重新
// 打开同一个实例。
class TunnelDialog : public FramelessDialog
{
    Q_OBJECT

public:
    TunnelDialog(SshTunnelManager *manager, const QString &targetLabel, QWidget *parent = nullptr);

private:
    void rebuildTable();
    void updateStats();
    void updateFormForType();
    void addRule();
    void removeSelected();

    SshTunnelManager *m_manager = nullptr;

    QComboBox *m_type = nullptr;
    QLabel *m_bindLabel = nullptr;
    QLineEdit *m_bindAddress = nullptr;
    QLabel *m_listenLabel = nullptr;
    QLineEdit *m_listenPort = nullptr;
    QLabel *m_targetLabel = nullptr;
    QLineEdit *m_targetHost = nullptr;
    QLineEdit *m_targetPort = nullptr;
    QLabel *m_errorLabel = nullptr;
    QPushButton *m_addButton = nullptr;
    QPushButton *m_removeButton = nullptr;
    QTableWidget *m_table = nullptr;
    QTimer *m_refreshTimer = nullptr;
};
