#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "core/recordingstore.h"

class QTableWidget;
class QPushButton;
class QLabel;

// 本机会话录制列表：查看、导出 .cast、导出审计 JSON、删除。
class RecordingsDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit RecordingsDialog(QWidget *parent = nullptr);

private:
    void reload();
    void updateSelection();
    void exportSelected();
    void exportAuditSelected();
    void deleteSelected();
    void openDirectory();

    QTableWidget *m_table = nullptr;
    QLabel *m_hint = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_audit = nullptr;
    QPushButton *m_delete = nullptr;
    QVector<RecordingEntry> m_entries;
};
