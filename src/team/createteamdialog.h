#pragma once

#include "app/framelessdialog.h"

class TeamStore;
struct Team;
class QLineEdit;
class QPlainTextEdit;
class QToolButton;
class QPushButton;
class QLabel;

// "创建团队"弹窗——对应设计稿(7a "03 团队")。接受后直接调
// TeamStore::createTeam()，调用方(TeamView)读 createdTeamId() 拿新团队 id
// 自动选中它，不需要另外监听 TeamStore::teamsChanged() 猜哪个是新建的。
//
// 复用同一个对话框做"编辑资料"(setEditingTeam())——跟 ConnectionDialog 的
// setEditingProfile() 是同一个做法：字段/校验/布局完全一样，只是标题、底栏
// 按钮文案、以及"确认"时调 createTeam() 还是 updateTeamProfile() 不同。
class CreateTeamDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit CreateTeamDialog(TeamStore *store, QWidget *parent = nullptr);

    QString createdTeamId() const { return m_createdTeamId; }

    // 切到"编辑资料"模式：预填字段、标题/按钮文案换成编辑语义，确认时调
    // TeamStore::updateTeamProfile() 而不是 createTeam()。
    void setEditingTeam(const Team &team);

private:
    void handleConfirmClicked();

    TeamStore *m_store = nullptr;
    QString m_createdTeamId;
    QString m_editingTeamId; // 非空 = 编辑模式

    QLabel *m_footerHintLabel = nullptr;
    QPushButton *m_confirmButton = nullptr;

    QLineEdit *m_nameEdit = nullptr;
    QLineEdit *m_orgEdit = nullptr;
    QPlainTextEdit *m_descriptionEdit = nullptr;
    QToolButton *m_requiresApprovalButton = nullptr;
    QToolButton *m_inviteOnlyButton = nullptr;
};
