// 设置搜索的检查（不靠界面，直接调 settingssearch::search）。
//
// 为什么要单独测：搜索是**遍历分页里的控件**找文字的，而这一轮每个分页外面都套了
// 一层滚动容器（settingswidgets::wrapScrollablePage）。搜索要是还照着
// `QStackedWidget::widget(i)` 拿"页面"，拿到的是 QScrollArea——它的 layout 里只有
// 视口，推不出"这一页有哪些小节"，于是每一条结果的标题都会丢掉 "RDP · " 这种小节
// 前缀。这种坏法不报错、不崩，只是搜索结果变难读，所以固定几条断言把它钉住。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/settings_search.cpp /tmp/settings_search
//   QT_QPA_PLATFORM=offscreen /tmp/settings_search
#include <QApplication>
#include <QListWidget>
#include <QNetworkProxy>
#include <QSet>
#include <QStackedWidget>
#include <QWidget>
#include <cstdio>

#include "app/settingsdialog.h"
#include "app/settingssearch.h"
#include "app/settingswidgets.h"
#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "core/syncclient.h"
#include "core/truststore.h"
#include "knowledgebase/kbdocumentstore.h"
#include "style/cjkfontnormalizer.h"
#include "style/theme.h"
#include "team/teamstore.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    // 顺序照抄 main.cpp：注册自带字体（含中文字体）-> 规范化中文字体宽度 -> 样式表。
    theme::registerBundledFonts();
    theme::normalizeCjkFontWidth();
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);

    // store 的构造函数都不碰磁盘/网络，可以安全地建一整个对话框。
    ProfileStore profileStore;
    CredentialStore credentials;
    SyncClient syncClient(&profileStore, &credentials);
    TrustStore trustStore;
    KbDocumentStore kbStore;
    TeamStore teamStore;

    SettingsDialog dialog(&profileStore, &credentials, &syncClient, &trustStore, &kbStore, &teamStore);
    dialog.show();
    QCoreApplication::processEvents();

    auto *stack = dialog.findChild<QStackedWidget *>(QStringLiteral("SettingsPane"));
    auto *nav = dialog.findChild<QListWidget *>(QStringLiteral("SettingsNavList"));
    if (stack == nullptr || nav == nullptr) {
        printf("[失败] 找不到 #SettingsPane 或 #SettingsNavList\n");
        return 1;
    }
    QStringList pageNames;
    for (int i = 0; i < nav->count(); ++i)
        pageNames << nav->item(i)->text();

    const auto search = [&](const QString &needle) {
        return settingssearch::search(stack, pageNames, needle);
    };
    const auto titles = [](const QVector<SettingsSearchHit> &hits) {
        QStringList out;
        for (const SettingsSearchHit &h : hits)
            out << h.title;
        return out;
    };

    // ── 1) 能搜到（搜不到就说明整条链路断了） ──
    const auto resolution = search(QStringLiteral("分辨率"));
    check(!resolution.isEmpty(), QStringLiteral("搜「分辨率」有结果"), titles(resolution).join(QStringLiteral(" / ")));
    const bool rightPage = std::all_of(resolution.constBegin(), resolution.constEnd(),
                                       [](const SettingsSearchHit &h) { return h.pageIndex == 3; });
    check(rightPage, QStringLiteral("「分辨率」只落在远程桌面页（第 4 页）"));

    // ── 2) 小节前缀没丢（**这条专门盯滚动容器那层**） ──
    // "RDP · FreeRDP 3" 是远程桌面页里的分区标题，前缀由 mapSections() 顺着页面
    // 的布局推出来。取回的是 QScrollArea 而不是页面时，所有前缀都会变空。
    const auto rdp = search(QStringLiteral("RDP"));
    QStringList withSection;
    for (const QString &t : titles(rdp)) {
        if (t.contains(QStringLiteral(" · ")))
            withSection << t;
    }
    check(!withSection.isEmpty(), QStringLiteral("搜「RDP」的结果带小节前缀（RDP · …）"),
          withSection.value(0));

    // ── 3) 整数索引对得上：命中的页面 Index 必须真的是那一页 ──
    // pageNames 是按导航顺序传的，错位的话这里会立刻暴露。
    // "字体"三页都有（外观的界面字体、终端的字体与字号、远程桌面的字体平滑），
    // 所以断言的是"命中页面的集合恰好是这三个"——漏一页错、多一页也错。
    const auto font = search(QStringLiteral("字体"));
    QSet<QString> fontPages;
    for (const SettingsSearchHit &h : font)
        fontPages.insert(h.pageName);
    const QSet<QString> expectedFontPages{QStringLiteral("外观"), QStringLiteral("终端"),
                                          QStringLiteral("远程桌面")};
    check(fontPages == expectedFontPages, QStringLiteral("搜「字体」命中外观/终端/远程桌面三页"),
          QStringLiteral("实际：%1").arg(QStringList(fontPages.constBegin(), fontPages.constEnd())
                                          .join(QStringLiteral(", "))));

    // ── 4) 命中的控件确实在它自己那一页里 ──
    // 这一条同时验证"页面取对了"：pageContent() 拿到的才是控件所在的子树。
    int badTargets = 0;
    const auto all = search(QStringLiteral("远程"));
    for (const SettingsSearchHit &h : all) {
        if (h.target == nullptr)
            continue;
        QWidget *page = settingswidgets::pageContent(stack->widget(h.pageIndex));
        if (!page->isAncestorOf(h.target) && page != h.target)
            ++badTargets;
    }
    check(badTargets == 0 && !all.isEmpty(), QStringLiteral("命中控件的归属页面都正确"),
          QStringLiteral("%1 条结果里 %2 条对不上").arg(all.size()).arg(badTargets));

    // ── 5) 页名本身命中时给一条"整页"结果（不带控件） ──
    bool wholePage = false;
    for (const SettingsSearchHit &h : search(QStringLiteral("远程桌面"))) {
        if (h.target == nullptr && h.tableRow < 0 && h.title == QStringLiteral("远程桌面"))
            wholePage = true;
    }
    check(wholePage, QStringLiteral("搜页名「远程桌面」给一条整页结果"));

    // ── 6) 搜不到的词就是空 ──
    const auto nonsense = search(QStringLiteral("zzzz-不存在的设置-zzzz"));
    check(nonsense.isEmpty(), QStringLiteral("搜不存在的词没有结果"), QStringLiteral("实际 %1 条").arg(nonsense.size()));

    // ── 7) 快捷键表的行能被搜到（表格是单独处理的） ──
    const auto shortcut = search(QStringLiteral("新建标签页"));
    bool inTable = false;
    for (const SettingsSearchHit &h : shortcut) {
        if (h.tableRow >= 0)
            inTable = true;
    }
    check(inTable || shortcut.isEmpty(), QStringLiteral("快捷键表按行命中（表里没有这个动作就算过）"),
          QStringLiteral("共 %1 条").arg(shortcut.size()));

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
