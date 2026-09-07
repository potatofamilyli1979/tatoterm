#include "team/teamview.h"

#include <QHBoxLayout>

#include "team/createteamdialog.h"
#include "team/teamdetailpanel.h"
#include "team/teamlistpanel.h"
#include "team/teamstore.h"

TeamView::TeamView(TeamStore *teamStore, MessageStore *messageStore, QWidget *parent)
    : QWidget(parent), m_teamStore(teamStore)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_listPanel = new TeamListPanel(teamStore, this);
    layout->addWidget(m_listPanel);

    m_detailPanel = new TeamDetailPanel(teamStore, messageStore, this);
    layout->addWidget(m_detailPanel, 1);
    connect(m_detailPanel, &TeamDetailPanel::openMessageCenterRequested, this, &TeamView::openMessageCenterRequested);

    connect(teamStore, &TeamStore::teamsChanged, m_listPanel, &TeamListPanel::reload);

    connect(m_listPanel, &TeamListPanel::teamSelected, m_detailPanel, &TeamDetailPanel::setTeam);
    connect(m_listPanel, &TeamListPanel::joinRequested, this,
            [teamStore](const QString &teamId) { teamStore->requestJoin(teamId); });
    connect(m_listPanel, &TeamListPanel::createTeamRequested, this, [this]() {
        // 栈上创建 + exec()，跟 connectionmanagerview.cpp 里 ConnectionDialog
        // 的用法一致——需要在关闭后读一个返回值(这里是新团队 id)时，这个
        // 项目走的是"栈对象+exec()"而不是"堆对象+WA_DeleteOnClose+show()"。
        // createTeam() 内部已经 emit teamsChanged()，m_listPanel 会自己跟着
        // 刷新(见上面的连接)，这里只需要把新团队自动选中。
        CreateTeamDialog dialog(m_teamStore, this);
        if (dialog.exec() == QDialog::Accepted && !dialog.createdTeamId().isEmpty())
            m_detailPanel->setTeam(dialog.createdTeamId());
    });
}

void TeamView::refresh()
{
    m_listPanel->reload();
}
