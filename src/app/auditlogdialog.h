#pragma once

#include "app/framelessdialog.h"

class TrustStore;
class QTableWidget;

// 设置 · 安全与密钥链 · "打开审计日志"——只读展示
// TrustStore::listAuditLogEntries()，纯查看，没有筛选/导出，这张表本来就
// 只在真实发生"主机指纹变化"事件时才增长，数据量不大。
class AuditLogDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit AuditLogDialog(TrustStore *trustStore, QWidget *parent = nullptr);

private:
    QTableWidget *m_table = nullptr;
};
