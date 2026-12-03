#pragma once

#include "app/framelessdialog.h"
#include "app/settingssearch.h"

class ProfileStore;
class CredentialStore;
class SyncClient;
class TrustStore;
class KbDocumentStore;
class TeamStore;
class QListWidget;
class QStackedWidget;
class QLineEdit;
class QScrollArea;

// 设置窗口——FramelessDialog 子类，960×660 固定大小，左侧 194px 分页导航
// (含底部"搜索设置"简单过滤框)+ 右侧 QStackedWidget 装 8 个分页。见
// design/TatoTerm_8a/TatoTerm UI v2.dc.html 的 8a 节、
// design/TatoTerm_8a/design/qt/readme.md 的 objectName 约定。
//
// 卡片尺寸是设计稿定的，不改；8 个分页里好几个的内容高度都超过正文区剩下的
// 621px，所以每页各自套了一层滚动区（settingswidgets::wrapScrollablePage），
// 放得下就不出滚动条。
//
// 搜索是全文的：搜的是各分页里实际出现的文字，结果列表点一条就切到那一页、
// 高亮命中的行，见 app/settingssearch.h。没有底部
// SettingsFooter("改动即时生效/恢复本页默认/关闭")工具条，每页改动直接
// 落盘生效，关闭只用 FramelessDialog 自带的标题栏 ✕。
class SettingsDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(ProfileStore *store, CredentialStore *credentials, SyncClient *syncClient,
                             TrustStore *trustStore, KbDocumentStore *kbStore, TeamStore *teamStore,
                             QWidget *parent = nullptr);

    // 按分页名称切换（"AI 助手"这种）。AI 面板的"去设置"用它直接落到
    // 对应页，而不是把用户丢在"通用"页自己找。
    void selectPage(const QString &name);

private:
    void handleSearchTextChanged(const QString &text);
    // 切到某条结果：换页、同步左侧导航的选中行、高亮这一页上所有命中。
    void jumpToHit(int index);
    void clearHighlights();
    // 当前这一页的滚动容器（每页外面套了一层，见 settingswidgets::wrapScrollablePage）
    QScrollArea *scrollAreaOfCurrentPage() const;

    QListWidget *m_nav = nullptr;
    // 搜索时代替导航列表显示的结果列表（"外观 › 中文字体"这样一条一条）。
    QListWidget *m_results = nullptr;
    QVector<SettingsSearchHit> m_hits;
    QList<QPointer<QWidget>> m_highlighted;
    QStringList m_pageNames;
    QStackedWidget *m_stack = nullptr;
    QLineEdit *m_search = nullptr;
};
