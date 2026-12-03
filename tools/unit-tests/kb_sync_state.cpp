// 知识库待同步状态：**没被服务端确认过的文档，不能被水位线挡在推送之外**。
//
// 用户反馈"几篇文档一直显示未同步，手动点同步也不行"。根因：performKbPush()
// 选文档用的是 documentsChangedSince(sync/kbLastSyncedAt)，而那个水位线取自
// 服务端 server_time、每轮同步都在前进。只要有一轮 push 没被服务端采纳
// (换了登录账号后文档属于旧账号被 rejected、时钟偏差、中途失败)，那篇文档的
// updatedAt 就落在水位线之下——之后 pull 和 push 用的都是同一个 since，两边
// 都绕开它，界面永远"待同步"。修法是选文档时补上 doc.unsynced()。
//
// 编译方式见 tools/unit-tests/README.md。
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>

#include "knowledgebase/kbdocumentstore.h"

static int g_failures = 0;

static void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++g_failures;
}

static bool contains(const QVector<KbDocument> &docs, const QString &id)
{
    for (const KbDocument &doc : docs) {
        if (doc.id == id)
            return true;
    }
    return false;
}

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::printf("建不了临时目录\n");
        return 1;
    }
    // 知识库默认落在 QStandardPaths::AppDataLocation 下；这里显式 open() 到
    // 临时目录，不碰用户自己的文档。
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTermTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermTest"));

    KbDocumentStore store;
    if (!store.open(tmp.path() + QStringLiteral("/knowledgebase"))) {
        std::printf("打不开临时知识库目录\n");
        return 1;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // 1) 已经同步过、又老于水位线的文档：不该再推一遍(避免每轮无谓重传)。
    const QString syncedId = store.createDocument(QStringLiteral("已同步"));
    store.saveBody(syncedId, QStringLiteral("正文"));
    store.markDocumentSynced(syncedId, now + 1000);
    check(store.documentsChangedSince(now + 5000).isEmpty(),
          QStringLiteral("已同步且老于水位线：不重复推送"));

    // 2) 本地有改动但没被服务端确认过、updatedAt 又已经落在水位线之下——正是
    //    那四篇被 rejected 的文档的状态。必须还能选出来。
    const QString strandedId = store.createDocument(QStringLiteral("搁浅"));
    store.saveBody(strandedId, QStringLiteral("正文"));
    store.markDocumentSynced(strandedId, now - 1000000);
    check(contains(store.documentsChangedSince(now + 5000), strandedId),
          QStringLiteral("未确认且老于水位线：仍然推送(修复的核心)"));

    // 3) 正常的新改动照旧按水位线选。
    //    不在这里顺带断言"已同步那篇不被带上"——同一次运行里几篇文档的
    //    updatedAt 可能是同一毫秒，用"这篇的 updatedAt - 1"当水位线时它也会
    //    被选进来(实测偶发失败)。那条性质由第 1 项断言(水位线明确晚于所有
    //    文档)覆盖。
    const QString freshId = store.createDocument(QStringLiteral("新改动"));
    store.saveBody(freshId, QStringLiteral("正文"));
    qint64 freshUpdatedAt = 0;
    for (const KbDocument &doc : store.listDocuments()) {
        if (doc.id == freshId)
            freshUpdatedAt = doc.updatedAt;
    }
    check(contains(store.documentsChangedSince(freshUpdatedAt - 1), freshId),
          QStringLiteral("水位线之后的新改动：照常推送"));

    std::printf(g_failures == 0 ? "\n全部通过\n" : "\n有 %d 项失败\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
