#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "ssh/sshkeymanager.h"

class QTableWidget;
class CredentialStore;

// 管理 ~/.ssh 下的密钥：生成 Ed25519、导入已有私钥、复制公钥。
// 选中的私钥路径可以被连接编辑对话框使用（selectedPrivateKey）。
class SshKeysDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit SshKeysDialog(QWidget *parent = nullptr);
    QString selectedPrivateKey() const { return m_selectedPrivateKey; }

private:
    void reload();
    void generateKey();
    void importKey();
    void copyPublicKey();
    void copyInstallCommand();
    void updateSelection();
    void setPassphrase();
    void forgetPassphrase();
    void reloadAgentKeys();
    void appendRow(const SshKeyInfo &info, bool encrypted, bool passphraseSaved);

    QTableWidget *m_table = nullptr;
    QVector<SshKeyInfo> m_infos;
    QVector<bool> m_encrypted;
    QVector<bool> m_passphraseSaved;
    QString m_selectedPrivateKey;
    class QTableWidget *m_agentTable = nullptr;
    class QLabel *m_agentHint = nullptr;
    class QPushButton *m_setPassphrase = nullptr;
    class QPushButton *m_forgetPassphrase = nullptr;
    CredentialStore *m_credentials = nullptr;
};
