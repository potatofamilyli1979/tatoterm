#pragma once

#include <QWidget>

class CredentialStore;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

// 设置 · AI 助手：接口地址、模型、API Key。
//
// 没有内置默认服务商——用户填什么用什么；三项不齐时终端里的 AI 面板只显示
// "尚未配置 + 去设置"。API Key 进系统密钥链（跟 SSH 密码同一套），不进
// QSettings、不参与账号同步。
class SettingsAiPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsAiPage(CredentialStore *credentials, QWidget *parent = nullptr);

protected:
    // 用户可能填完直接点窗口关闭——QLineEdit 的 editingFinished 在窗口整体
    // 关闭时不一定发得出来，所以隐藏时补一次"还有没保存的改动"的落盘。
    void hideEvent(QHideEvent *event) override;

private:
    void saveEndpoint();
    void saveApiKey();
    void setStatus(const QString &text, bool error = false);

    CredentialStore *m_credentials = nullptr;
    QLineEdit *m_baseUrl = nullptr;
    QLineEdit *m_model = nullptr;
    QLineEdit *m_apiKey = nullptr;
    QLabel *m_status = nullptr;
    QCheckBox *m_shellIntegration = nullptr;
    QPushButton *m_viewScript = nullptr;
    bool m_endpointDirty = false;
    bool m_keyDirty = false;
};
