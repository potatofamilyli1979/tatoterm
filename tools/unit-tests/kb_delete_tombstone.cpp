// 知识库"删了又被云端版本复活"的回归测试。
//
// 用户反馈：删除一篇已同步的文档，弹"保留云端 / 保留本地"冲突框，选哪个都
// 删不掉。根因不在 UI，而在这条链路上：
//   1. performKbPush() 之前先 pull，pull 把刚删掉的文档原样落回本地；
//   2. documentsChangedSince() 把它当"有改动"重新推上去，于是同一批里既推
//      文档又推墓碑；
//   3. 服务端按 updated_at 判：墓碑时间早于文档时间 → 返回冲突；
//   4. 客户端**无条件**清墓碑，删除意图丢失，从此再也删不掉。
//
// 修法在 store 这一层：有墓碑的 id 不再出现在 documentsChangedSince() 里，
// applyRemoteDocument() 也不能复活它（云端更新更晚时把墓碑顶到它之后，让
// 下一轮 push 里的删除赢）。这个测试把这三条钉住。
//
// 跑法：
//   bash tools/build_against_app.sh tools/unit-tests/kb_delete_tombstone.cpp /tmp/kb_delete_tombstone
//   QT_QPA_PLATFORM=offscreen /tmp/kb_delete_tombstone
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "knowledgebase/kbdocumentstore.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir dir;
    KbDocumentStore store;
    if (!store.open(dir.path())) {
        std::printf("打开临时知识库失败\n");
        return 2;
    }

    const QString id = store.createDocument(QStringLiteral("待删除的文档"));
    store.saveBody(id, QStringLiteral("hello"));

    // 先让它"同步过"（serverId 非空）：applyRemoteDocument 会用云端版本覆盖
    // 本地并打上 serverId/syncedAt，相当于 pull 落地过一次。
    KbDocument remote;
    remote.id = id;
    remote.title = QStringLiteral("待删除的文档");
    remote.updatedAt = QDateTime::currentMSecsSinceEpoch() + 1000;
    check(store.applyRemoteDocument(remote, QStringLiteral("hello"), false),
          QStringLiteral("先模拟一次 pull 让文档变成已同步"));

    const QString bodyPath = store.rootDir() + QLatin1Char('/') + id + QStringLiteral(".md");
    const QString sidecarPath = store.rootDir() + QLatin1Char('/') + id + QStringLiteral(".json");
    check(QFile::exists(bodyPath) && QFile::exists(sidecarPath), QStringLiteral("删除前两个文件都在"));

    // 删除：文件清掉 + 留一条墓碑。
    check(store.removeDocument(id), QStringLiteral("删除返回成功"));
    check(!QFile::exists(bodyPath) && !QFile::exists(sidecarPath), QStringLiteral("删除后文件真的没了"));
    check(store.pendingTombstoneTime(id) >= 0, QStringLiteral("留下了待推送的墓碑"));

    // 关键 1：墓碑没被服务端确认之前，它不能出现在待推送文档里——否则同一批
    // 里既推文档又推墓碑，服务端必判冲突。
    {
        bool found = false;
        for (const KbDocument &doc : store.documentsChangedSince(0)) {
            if (doc.id == id)
                found = true;
        }
        check(!found, QStringLiteral("已打墓碑的文档不会再被当成改动推送"));
    }

    // 关键 2：pull 回来一篇同 id 的云端版本，不能把它复活。
    {
        KbDocument cloud = remote;
        cloud.updatedAt = QDateTime::currentMSecsSinceEpoch() + 2000; // 比本地删除时间还新
        const bool applied = store.applyRemoteDocument(cloud, QStringLiteral("from cloud"), false);
        check(!applied, QStringLiteral("云端版本不会覆盖'已删除'状态"));
        check(!QFile::exists(bodyPath) && !QFile::exists(sidecarPath),
              QStringLiteral("被删的文件没有被云端版本重新写回来"));
        const qint64 tombstone = store.pendingTombstoneTime(id);
        check(tombstone > cloud.updatedAt,
              QStringLiteral("云端更新更晚时，墓碑被顶到它之后（下一轮删除能赢）"),
              QStringLiteral("墓碑 %1 / 云端 %2").arg(tombstone).arg(cloud.updatedAt));
    }

    // 关键 3：删除意图一直保留，直到服务端确认（这里只验证墓碑没被本地清掉）。
    check(store.pendingTombstoneTime(id) >= 0, QStringLiteral("冲突之后墓碑仍然在，删除还会重试"));

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
