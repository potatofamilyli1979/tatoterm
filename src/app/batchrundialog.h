#pragma once

#include "app/framelessdialog.h"

class ProfileStore;
class CredentialStore;
class BatchRunner;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;
class QPushButton;
class QLabel;

// 多主机批量执行：选主机、写一条命令、设并发/超时，确认后并发跑，
// 每台的退出码/输出汇总在下面。真正的调度在 app/batchrunner.*。
class BatchRunDialog : public FramelessDialog
{
    Q_OBJECT

public:
    BatchRunDialog(ProfileStore *store, CredentialStore *credentials, QWidget *parent = nullptr);

protected:
    // 跑着的时候关窗口 = 取消全部任务，先问一句；不能静默把任务丢了。
    void reject() override;

private:
    void buildUi();
    void reloadHosts();
    void setAllChecked(bool checked);
    void startRun();
    void cancelRun();
    void updateResultRow(int index);
    void showResultDetails();
    QVector<qint64> selectedProfileIds() const;

    ProfileStore *m_store = nullptr;
    CredentialStore *m_credentials = nullptr;
    BatchRunner *m_runner = nullptr;

    QLineEdit *m_filter = nullptr;
    QListWidget *m_hosts = nullptr;
    QPlainTextEdit *m_command = nullptr;
    QSpinBox *m_concurrency = nullptr;
    QSpinBox *m_timeout = nullptr;
    QPushButton *m_start = nullptr;
    QPushButton *m_cancel = nullptr;
    QPushButton *m_close = nullptr;
    QLabel *m_progress = nullptr;
    QTableWidget *m_results = nullptr;
    QPlainTextEdit *m_output = nullptr;
};
