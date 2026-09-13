#pragma once

#include <QStringList>
#include <QVector>

#include "app/framelessdialog.h"

class TrustStore;
class SyncClient;
class AssistApi;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTableWidget;
class QWidget;

// 审计日志——分两类看：
//   * 主机指纹变更（本机 TrustStore::listAuditLogEntries()）
//   * 远程协助（设计 §9.7）
//
// **远程协助这一类读的是服务端记录（`AssistSession` + `AssistEvent`），不是
// 本机另开一张表**。设计 §9.7 原来写的是"本地 `assist_audit` + 服务端记录"，
// 实现时改了主意，理由：
//   1. 服务端那份才是权威的（谁、什么时候、双方 IP、权限、结束原因，REST 那几个
//      动作端点每一步都落一行 `AssistEvent`）。本地再存一份就有两个真源，一旦
//      不一致，"以哪个为准"没有答案。
//   2. "谁协助过我"本来就是账号级的问题——换台机器登录也该看得到，本地表做不到。
//   3. 本地表原本要承担的那些"服务端不知道的东西"（录制的本地文件路径、共享的
//      是哪个 tab）现在要么还不存在（录制是 P3），要么已经在 `target_labels` 里。
// 等 P3 做录制时再把本地表加回来——那时它才真的有只有本机知道的内容要记。
//
// **没登录时**这一类显示一句说明（记录在服务端，要登录才看得到），而不是一张
// 让用户以为"没有记录"的空表——那两种"空"含义完全不同。
class AuditLogDialog : public FramelessDialog
{
    Q_OBJECT

public:
    AuditLogDialog(TrustStore *trustStore, SyncClient *syncClient, QWidget *parent = nullptr);

private:
    void buildFingerprintTable();
    void buildAssistPage();
    void loadAssistSessions();
    // 按输入框里的关键字过滤协助记录（对方、共享内容、结束原因）。服务端一次
    // 最多给 200 条，在本地筛就够，不必再打一次 REST。
    void applyAssistFilter();
    void showCategory(int index);

    TrustStore *m_trustStore = nullptr;
    SyncClient *m_sync = nullptr;
    AssistApi *m_assistApi = nullptr;
    QWidget *m_categoryBar = nullptr;
    QStackedWidget *m_stack = nullptr;
    QTableWidget *m_fingerprintTable = nullptr;
    QTableWidget *m_assistTable = nullptr;
    QWidget *m_assistFilterRow = nullptr;
    QLineEdit *m_assistFilter = nullptr;
    QLabel *m_assistStatus = nullptr;
    // 拉到之后在本地留一份，过滤时直接用。
    QVector<QStringList> m_assistRows;
    bool m_assistLoaded = false;
};
