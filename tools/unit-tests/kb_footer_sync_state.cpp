// 知识库编辑器底部那个"待同步/已同步"标签：必须按文档真实状态显示。
//
// 用户反馈"右下角仍然显示待同步，重新保存和点立即同步都一样"。查下来同步本身是好的
// (有四篇的时间戳已经更新成服务端确认过)，问题在 KbEditorView::updateSaveState()——
// 那一行是 Phase 8b 的占位实现，写死 setText("本地 · 待同步")，注释还留着"这轮
// syncedAt 恒为 0"，接上真实同步(Phase 8c)之后没人改。于是任何文档、任何时间都显示
// 待同步。修法是按 store 里的 unsynced()/serverId 算，并在同步完成后
// (KbView::refresh() -> refreshFromStoreIfUnmodified()) 也刷一次——push 成功只把
// syncedAt 往前推、不改 updatedAt，不补这一步标签就不会跟着变。
//
// 编译方式见 tools/unit-tests/README.md。
// 编译方式见 tools/unit-tests/README.md。

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QLabel>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>

#include "knowledgebase/kbeditorview.h"
#include "knowledgebase/kbdocumentstore.h"

static int g_fail = 0;
static void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok) ++g_fail;
}

static QString footerSyncLabel(QWidget *root)
{
    // 底部那个标签没有 objectName，取"文本是同步状态"的那个。
    for (QLabel *label : root->findChildren<QLabel *>()) {
        const QString t = label->text();
        if (t.contains(QStringLiteral("待同步")) || t.contains(QStringLiteral("已同步")))
            return t;
    }
    return QString();
}

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTermTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermTest"));

    KbDocumentStore store;
    if (!store.open(tmp.path() + QStringLiteral("/knowledgebase"))) {
        std::printf("打不开临时目录\n");
        return 1;
    }

    KbEditorView view(&store, nullptr, nullptr);
    view.resize(900, 600);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // 1) 服务端确认过的文档 → 已同步
    const QString synced = store.createDocument(QStringLiteral("已同步的文档"));
    store.saveBody(synced, QStringLiteral("正文"));
    store.markDocumentSynced(synced, now + 10000);
    view.openDocument(synced);
    check(footerSyncLabel(&view) == QStringLiteral("已同步"),
          QStringLiteral("已同步的文档：底部显示「已同步」"));

    // 2) 本地有新改动、服务端还没确认 → 待同步
    const QString pending = store.createDocument(QStringLiteral("待同步的文档"));
    store.saveBody(pending, QStringLiteral("正文"));
    store.markDocumentSynced(pending, now - 10000);
    view.openDocument(pending);
    check(footerSyncLabel(&view) == QStringLiteral("本地 · 待同步"),
          QStringLiteral("本地有未确认改动：底部显示「本地 · 待同步」"));

    // 3) 切回已同步那篇 → 跟着变回去(标签不是一次性的)
    view.openDocument(synced);
    check(footerSyncLabel(&view) == QStringLiteral("已同步"),
          QStringLiteral("切回已同步文档：标签跟着变"));

    std::printf(g_fail == 0 ? "\n全部通过\n" : "\n有 %d 项失败\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
