#pragma once

#include "app/framelessdialog.h"
#include "knowledgebase/kbdocument.h"

class TeamStore;
class QRadioButton;
class QComboBox;
class QButtonGroup;
class QLabel;
class QPushButton;

// 知识库文档的共享设置弹窗——三选一互斥范围(仅自己/团队共享/公开共享)，对应
// 设计稿 7a/02"文档共享"。这一轮没有真实服务端，"共享"只是把选择写回
// KbDocument 的三个新字段(见 kbdocument.h)，不会真的让别人看到；TeamStore
// 同样是纯内存模拟，"团队共享"的团队下拉只列 TeamStore::myTeams()。
//
// 调用方(KbEditorView)负责在 exec()==Accepted 后读 selected*() 三个值、写回
// m_meta、调 KbDocumentStore::updateMetadata()——这个类本身不碰
// KbDocumentStore，只负责"选择"这一步，跟 ConnectionDialog 返回
// savedProfile() 而不是自己写数据库是同一个分工。
class ShareDialog : public FramelessDialog
{
    Q_OBJECT

public:
    ShareDialog(TeamStore *teamStore, const QString &documentTitle, const KbDocument &current,
                QWidget *parent = nullptr);

    KbShareScope selectedScope() const;
    QString selectedTeamId() const;
    bool selectedEditable() const;

private:
    void refreshFooterButtonText();
    void refreshTeamFieldsEnabled();

    TeamStore *m_teamStore = nullptr;
    QRadioButton *m_privateRadio = nullptr;
    QRadioButton *m_teamRadio = nullptr;
    QRadioButton *m_publicRadio = nullptr;
    QButtonGroup *m_scopeGroup = nullptr;
    QComboBox *m_teamCombo = nullptr;
    QRadioButton *m_readOnlyRadio = nullptr;
    QRadioButton *m_editableRadio = nullptr;
    QLabel *m_currentScopeLabel = nullptr;
    QPushButton *m_confirmButton = nullptr;
};
