#pragma once

#include "app/framelessdialog.h"
#include "ssh/sshworker.h"

class QCheckBox;
class QPushButton;

// 主机指纹确认（P2 安全）：
//   Unknown 首次连接：默认可以继续，可勾选记住；
//   Changed/Other 指纹变化：默认拒绝，**必须勾选"已核对"才能继续**，
//   旧/新指纹并列展示，更新 known_hosts 需另外显式勾选（默认不更新）。
class HostKeyDialog : public FramelessDialog
{
    Q_OBJECT

public:
    HostKeyDialog(SshWorker::HostKeyStatus status, const QString &host, quint16 port,
                  const QString &newFingerprint, const QString &oldFingerprint, QWidget *parent = nullptr);

    bool remember() const;
    bool accepted() const { return m_accepted; }

private:
    void acceptWithContinue();

    SshWorker::HostKeyStatus m_status;
    QCheckBox *m_acknowledge = nullptr;
    QCheckBox *m_remember = nullptr;
    QPushButton *m_continue = nullptr;
    bool m_accepted = false;
};
