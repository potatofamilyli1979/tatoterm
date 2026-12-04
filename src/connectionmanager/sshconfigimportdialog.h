#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "ssh/sshconfigparser.h"

class QTableWidget;

// 从 ~/.ssh/config 解析出的 Host 列表，勾选后导入为连接。
// known_hosts 不在这里导入——libssh 连接时直接使用系统那份（见
// ssh/sshjumpauth.h 的注释），重复导入反而会造出两套信任状态。
class SshConfigImportDialog : public FramelessDialog
{
    Q_OBJECT

public:
    SshConfigImportDialog(const QVector<SshConfigHost> &hosts, const QString &configPath,
                          QWidget *parent = nullptr);

    QVector<SshConfigHost> selectedHosts() const;

private:
    QVector<SshConfigHost> m_hosts;
    QTableWidget *m_table = nullptr;
};
