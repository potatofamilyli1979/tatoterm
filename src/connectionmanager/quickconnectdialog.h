#pragma once

#include "app/framelessdialog.h"

class ProfileStore;
class QLineEdit;
class QListWidget;

// Ctrl+K 命令面板——跨全部连接搜索，Enter 直接连接，不用先切回连接 tab
// 再在主机列表里找。复用 connectionmanager/searchquery.h 的同一套 token
// 解析逻辑，跟 HostListView 的搜索行为保持一致(不重新发明一套匹配规则)。
class QuickConnectDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit QuickConnectDialog(ProfileStore *store, QWidget *parent = nullptr);

    // exec() 返回 Accepted 后，调用方用这个取选中的 profile id。
    qint64 selectedProfileId() const { return m_selectedProfileId; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void applyFilter(const QString &text);
    void acceptCurrent();

    ProfileStore *m_store = nullptr;
    QLineEdit *m_search = nullptr;
    QListWidget *m_list = nullptr;
    qint64 m_selectedProfileId = 0;
};
