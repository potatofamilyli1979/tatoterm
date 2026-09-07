#pragma once

#include <QWidget>

class TeamStore;
class QLineEdit;
class QVBoxLayout;

// 团队视图左栏——对应设计稿(7a "03 团队")的第二列：搜索 + "创建团队" + "我的
// 团队"分节 + "搜索结果"分节(只在搜索框有文字时出现)。跟 KbDocListPanel/
// GroupPanel 是同一个"顶部主按钮+分节列表"节奏，但这里的行需要两行文字
// (名称+角色 tag / org·人数·共享数)，FilterRow 单行文字的形状不够用，
// 改在 .cpp 里写两个局部行 widget。
class TeamListPanel : public QWidget
{
    Q_OBJECT

public:
    explicit TeamListPanel(TeamStore *store, QWidget *parent = nullptr);

public slots:
    void reload();

signals:
    void teamSelected(const QString &teamId);
    void createTeamRequested();
    void joinRequested(const QString &teamId);

private:
    void rebuildRows();

    TeamStore *m_store = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QVBoxLayout *m_rowsLayout = nullptr;
    QString m_selectedTeamId;
};
