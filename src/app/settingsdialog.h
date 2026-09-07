#pragma once

#include "app/framelessdialog.h"

class ProfileStore;
class CredentialStore;
class SyncClient;
class TrustStore;
class KbDocumentStore;
class TeamStore;
class QListWidget;
class QStackedWidget;
class QLineEdit;

// 设置窗口——FramelessDialog 子类，960×660 固定大小，左侧 194px 分页导航
// (含底部"搜索设置"简单过滤框)+ 右侧 QStackedWidget 装 8 个分页。见
// design/TatoTerm_8a/TatoTerm UI v2.dc.html 的 8a 节、
// design/TatoTerm_8a/design/qt/readme.md 的 objectName 约定。
//
// 这一轮明确不做的(见 Phase 6d 计划"这轮的取舍")：搜索是"过滤当前可见的
// 分页列表项"这个简化版，不是"跳转到具体某一行并高亮"；没有底部
// SettingsFooter("改动即时生效/恢复本页默认/关闭")工具条，每页改动直接
// 落盘生效，关闭只用 FramelessDialog 自带的标题栏 ✕。
class SettingsDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(ProfileStore *store, CredentialStore *credentials, SyncClient *syncClient,
                             TrustStore *trustStore, KbDocumentStore *kbStore, TeamStore *teamStore,
                             QWidget *parent = nullptr);

private:
    void handleSearchTextChanged(const QString &text);

    QListWidget *m_nav = nullptr;
    QStackedWidget *m_stack = nullptr;
    QLineEdit *m_search = nullptr;
};
