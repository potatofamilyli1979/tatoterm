#pragma once

#include <QWidget>

#include "knowledgebase/kbcategorypanel.h"

class KbDocumentStore;
class KbDocListModel;
class KbDocFilterProxyModel;
class QListView;
class QLabel;

// 文档列表列——对应设计稿 6a/04 的第二列。model/proxy/delegate 三件套移植自
// mdnote 的 Sidebar 那一套，objectName("DocList") 接现成 QSS。
class KbDocListPanel : public QWidget
{
    Q_OBJECT

public:
    explicit KbDocListPanel(KbDocumentStore *store, QWidget *parent = nullptr);

    void reload();
    void setKbFilter(const KbFilter &filter);
    void setSearchText(const QString &text);
    void selectDocument(const QString &id);

signals:
    void documentSelected(const QString &id);
    void newDocumentRequested();
    // 用户右键"删除文档"或者按 Delete 键。真正的确认与落盘在 KbView 做
    // （它同时知道编辑器当前打开的是哪一篇、删完要清空编辑器）。
    void deleteDocumentRequested(const QString &id);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void updateFooter();

    KbDocumentStore *m_store = nullptr;
    KbDocListModel *m_model = nullptr;
    KbDocFilterProxyModel *m_proxy = nullptr;
    QListView *m_listView = nullptr;
    QLabel *m_footerLabel = nullptr;
};
