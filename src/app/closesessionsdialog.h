#pragma once

#include <QVector>

#include "app/framelessdialog.h"

class QCheckBox;

// 关窗口时弹的逐条勾选清单——交互规格"关窗口"一条："有活动会话时列出清单
// 逐条勾选确认；被勾掉的会话不断开，转为「后台保持」（仅 SSH/本地，远程
// 桌面必须断）"。默认全部勾选(=断开，跟"点了关闭窗口"这个动作的默认
// 意图一致)；SSH/本地的勾选框可以取消(取消 = 保留到后台继续跑)；远程
// 桌面(RDP/SPICE/VNC)的勾选框强制勾上且禁用，不给"保留"这个选项。
class CloseSessionsDialog : public FramelessDialog
{
    Q_OBJECT

public:
    struct Item
    {
        QString protocolCode;
        QString title;
        bool canKeepInBackground = false; // false = 远程桌面，必须断开
    };

    explicit CloseSessionsDialog(const QVector<Item> &items, QWidget *parent = nullptr);

    // exec() 返回 QDialog::Accepted 后，调用方用这个取每一项的最终结果——
    // 跟构造时传入的 items 等长、顺序一一对应，true = 断开，false = 保留
    // 到后台(canKeepInBackground 为 false 的项恒为 true)。
    QVector<bool> disconnectFlags() const;

private:
    QVector<QCheckBox *> m_checkboxes;
};
