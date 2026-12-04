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
    void appendRow(const SshKeyInfo &info, bool encrypted);

    QTableWidget *m_table = nullptr;
    QVector<SshKeyInfo> m_infos;
    QString m_selectedPrivateKey;
    CredentialStore *m_credentials = nullptr;
};
