#include "app/accountsyncdialog.h"

#include <QVBoxLayout>

#include "app/accountsyncpanel.h"
#include "style/theme.h"

AccountSyncDialog::AccountSyncDialog(SyncClient *syncClient, ProfileStore *store, KbDocumentStore *kbStore,
                                    QWidget *parent)
    : FramelessDialog(parent)
{
    setWindowTitle(tr("账号"));
    setFixedWidth(380);

    auto *root = bodyLayout();
    root->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());

    auto *panel = new AccountSyncPanel(syncClient, store, kbStore, this);
    connect(panel, &AccountSyncPanel::modeChanged, this, &QWidget::adjustSize);
    root->addWidget(panel);
}
