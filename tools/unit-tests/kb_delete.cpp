// 知识库删除的边界：文件本来就不存在时应当视为删干净，不能误报"权限"。
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "knowledgebase/kbdocumentstore.h"

namespace
{
int failures = 0;
void check(bool ok, const QString &what)
{
    std::printf("%s %s\n", ok ? "[通过]" : "[失败]", qPrintable(what));
    if (!ok)
        ++failures;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    KbDocumentStore store;
    check(store.open(dir.path() + QStringLiteral("/kb")), QStringLiteral("打开临时知识库"));

    const QString id = store.createDocument(QStringLiteral("删除测试"));
    check(!id.isEmpty(), QStringLiteral("创建文档"));
    check(store.saveBody(id, QStringLiteral("body\n")), QStringLiteral("写入正文"));

    check(store.removeDocument(id), QStringLiteral("首次删除成功"));
    check(!QFile::exists(dir.path() + QStringLiteral("/kb/") + id + QStringLiteral(".md")),
          QStringLiteral("正文已删除"));
    check(!QFile::exists(dir.path() + QStringLiteral("/kb/") + id + QStringLiteral(".json")),
          QStringLiteral("sidecar 已删除"));

    // 再删一次：两个文件都不在了，仍应成功（幂等），不能弹权限错误。
    check(store.removeDocument(id), QStringLiteral("重复删除仍成功（幂等）"));

    // 只剩正文、sidecar 已经被清掉的情况：也必须把正文删掉并返回成功。
    const QString orphan = QStringLiteral("orphan-doc");
    QFile body(dir.path() + QStringLiteral("/kb/") + orphan + QStringLiteral(".md"));
    check(body.open(QIODevice::WriteOnly), QStringLiteral("构造孤立正文"));
    body.write("orphan\n");
    body.close();
    check(store.removeDocument(orphan), QStringLiteral("孤立正文也算删干净"));
    check(!QFile::exists(body.fileName()), QStringLiteral("孤立正文已删除"));

    std::printf("\n%s（失败 %d 项）\n", failures == 0 ? "全部通过" : "有失败", failures);
    return failures == 0 ? 0 : 1;
}
