#pragma once

#include <QWidget>

class QLineEdit;
class QTableWidget;
class QLabel;
class QWidget;

// 设置 · 快捷键——设计稿 8a/05。真正接生效：13 个可编辑动作(见
// ShortcutRegistry 的动作清单)支持点按键单元格弹出 ShortcutCaptureDialog
// 录入(弹窗而不是表格原地换控件——原地换控件在 QTableWidget 里踩了行高/
// 单元格几何的坑，见 shortcutcapturedialog.h 类注释)、当场冲突检测
// (ConflictBar)、单条/全部恢复默认、导出当前绑定为 JSON。Ctrl+1..8(切到第
// N 个会话)和远程桌面两条(交互规格钦定不开放改键)继续是纯展示行。
class SettingsShortcutsPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsShortcutsPage(QWidget *parent = nullptr);

private:
    void rebuildTable();
    void applyFilter();
    void beginCapture(const QString &actionId);
    void showConflict(const QString &conflictActionId);
    void handleExport();
    void handleResetAll();

    QLineEdit *m_search = nullptr;
    QWidget *m_scopeFilter = nullptr;
    int m_scopeFilterIndex = 0; // 0=全部,1=窗口,2=终端,3=远程桌面,4=知识库
    QWidget *m_conflictBar = nullptr;
    QLabel *m_conflictLabel = nullptr;
    QTableWidget *m_table = nullptr;
};
