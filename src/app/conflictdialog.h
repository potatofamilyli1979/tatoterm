#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "core/syncclient.h"

class QButtonGroup;
class QRadioButton;

// 冲突策略是"每次询问"时，一轮 syncNow() 跑完弹出的对话框——见
// SyncClient::finishSync() 的注释："事后补确认"而不是"同步过程中真的暂停"：
// 冲突条目在 push 响应处理时已经按现有逻辑立刻用服务端版本覆盖了本机，这个
// 对话框只是让用户逐条选"保留云端结果(什么都不用做)"还是"改回本机版本
// (调 SyncClient::ConflictItem::keepLocal())"。参照
// src/app/closesessionsdialog.cpp 的形状：FramelessDialog + 顶部说明文字 +
// QScrollArea 装一列条目行 + 收集每行状态 + 底部批量操作按钮。
class ConflictDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit ConflictDialog(const QVector<SyncClient::ConflictItem> &items, QWidget *parent = nullptr);

private:
    void setAllRows(bool keepLocal);
    void applySelections();

    QVector<SyncClient::ConflictItem> m_items;
    QVector<QButtonGroup *> m_rowGroups;   // 跟 m_items 等长，每个是该行"保留云端/改回本机"的互斥组
    QVector<QRadioButton *> m_keepLocalRadios; // 同上，直接存"改回本机"那个单选钮方便批量操作
};
