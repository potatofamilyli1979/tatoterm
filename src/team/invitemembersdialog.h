#pragma once

#include <QStringList>

#include "app/framelessdialog.h"

class TeamStore;
class QLineEdit;
class QHBoxLayout;
class QLabel;

// "邀请成员"弹窗——对应设计稿(7a "03 团队")。邮箱地址走"回车加一个 tag
// chip"的输入方式，仿 KbEditorView::rebuildTagsRow() 的标签 chip 做法，只是
// chip 这里可以点掉(邀请列表允许在发送前反悔移除)。
class InviteMembersDialog : public FramelessDialog
{
    Q_OBJECT

public:
    InviteMembersDialog(TeamStore *store, const QString &teamId, QWidget *parent = nullptr);

private:
    void handleEmailEditingFinished();
    void addEmail(const QString &email);
    void rebuildTagsRow();
    void handleSendClicked();

    TeamStore *m_store = nullptr;
    QString m_teamId;
    QStringList m_pendingEmails;

    QWidget *m_tagsRow = nullptr;
    QHBoxLayout *m_tagsLayout = nullptr;
    QLineEdit *m_emailEdit = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QLabel *m_countLabel = nullptr;
};
