// 命令片段（P1-3）的模型与本地存储：变量解析/渲染、JSON 持久化、坏数据退化。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/snippets.cpp /tmp/snippets
//   QT_QPA_PLATFORM=offscreen /tmp/snippets
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QTemporaryDir>
#include <cstdio>

#include "core/snippet.h"
#include "core/snippetstore.h"

static int g_failures = 0;
static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static Snippet makeSnippet(const QString &name, const QString &command)
{
    Snippet snippet;
    snippet.name = name;
    snippet.command = command;
    snippet.description = QStringLiteral("说明");
    snippet.tags = {QStringLiteral("ops")};
    return snippet;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // ── 变量解析 ──
    {
        check(snippetVariables(QStringLiteral("uptime")).isEmpty(), QStringLiteral("没有占位符时变量为空"));
        const QString command = QStringLiteral("ssh {{user:root}}@{{host}} && echo {{user}}");
        const QStringList vars = snippetVariables(command);
        check(vars == QStringList({QStringLiteral("user"), QStringLiteral("host")}),
              QStringLiteral("变量按出现顺序去重"), vars.join(QLatin1Char(',')));
        const QHash<QString, QString> defaults = snippetDefaults(command);
        check(defaults.value(QStringLiteral("user")) == QStringLiteral("root"),
              QStringLiteral("带默认值"));
        check(!defaults.contains(QStringLiteral("host")), QStringLiteral("没有默认值的不进 defaults"));
    }

    // ── 渲染 ──
    {
        const QString command = QStringLiteral("ssh {{user:root}}@{{host}} {{missing}}");
        QHash<QString, QString> values;
        values.insert(QStringLiteral("host"), QStringLiteral("10.0.0.1"));
        const QString rendered = renderSnippet(command, values);
        check(rendered == QStringLiteral("ssh root@10.0.0.1 {{missing}}"),
              QStringLiteral("值优先、缺值退回默认、都没有保留占位符"), rendered);
        values.insert(QStringLiteral("user"), QStringLiteral("david"));
        check(renderSnippet(command, values).startsWith(QStringLiteral("ssh david@10.0.0.1")),
              QStringLiteral("显式值覆盖默认值"));
        check(renderSnippet(QStringLiteral("echo {{x:}}"), {}).startsWith(QStringLiteral("echo ")),
              QStringLiteral("空默认值渲染成空串"));
        check(renderSnippet(QStringLiteral("awk '{{print $1}}'"), {}) == QStringLiteral("awk '{{print $1}}'"),
              QStringLiteral("不像变量名的花括号不动"));
    }

    QTemporaryDir dir;
    check(dir.isValid(), QStringLiteral("临时目录可用"));
    const QString path = dir.filePath(QStringLiteral("snippets.json"));

    // ── CRUD + 持久化 ──
    QString firstId;
    {
        SnippetStore store(path);
        check(store.snippets().isEmpty(), QStringLiteral("初始为空"));
        firstId = store.add(makeSnippet(QStringLiteral("看磁盘"), QStringLiteral("df -h")));
        check(!firstId.isEmpty() && store.snippets().size() == 1, QStringLiteral("新增一条"));
        check(store.snippet(firstId).command == QStringLiteral("df -h"), QStringLiteral("按 id 取回"));
        check(store.add(makeSnippet(QString(), QStringLiteral("x"))).isEmpty(),
              QStringLiteral("空名称不合法"));

        Snippet second = makeSnippet(QStringLiteral("看进程"), QStringLiteral("ps aux --sort=-%cpu | head"));
        second.tags = {QStringLiteral("ops"), QStringLiteral("perf")};
        const QString secondId = store.add(second);
        check(!secondId.isEmpty(), QStringLiteral("新增第二条"));

        Snippet updated = store.snippet(firstId);
        updated.name = QStringLiteral("看磁盘占用");
        updated.command = QStringLiteral("df -h /");
        const qint64 createdAt = updated.createdAt;
        check(store.update(updated), QStringLiteral("更新一条"));
        check(store.snippet(firstId).name == QStringLiteral("看磁盘占用")
                  && store.snippet(firstId).createdAt == createdAt
                  && store.snippet(firstId).updatedAt >= createdAt,
              QStringLiteral("更新时间但保留创建时间"));
        check(!store.update(makeSnippet(QStringLiteral("不存在"), QStringLiteral("true"))),
              QStringLiteral("更新不存在的 id 失败"));
        check(store.remove(secondId) && store.snippets().size() == 1, QStringLiteral("删除一条"));
    }

    {
        // 新实例从同一个文件读回来。
        SnippetStore reloaded(path);
        check(reloaded.snippets().size() == 1, QStringLiteral("重新加载条数"));
        if (!reloaded.snippets().isEmpty()) {
            const Snippet &snippet = reloaded.snippets().first();
            check(snippet.id == firstId && snippet.name == QStringLiteral("看磁盘占用")
                      && snippet.command == QStringLiteral("df -h /"),
                  QStringLiteral("字段往返一致"));
            check(snippet.tags.contains(QStringLiteral("ops")), QStringLiteral("标签往返一致"));
        }
    }

    // ── 坏文件当空，之后还能正常写 ──
    {
        const QString badPath = dir.filePath(QStringLiteral("bad.json"));
        {
            QFile bad(badPath);
            bad.open(QIODevice::WriteOnly);
            bad.write("not json");
        }
        SnippetStore store(badPath);
        check(store.snippets().isEmpty(), QStringLiteral("坏 JSON 当空"));
        check(!store.add(makeSnippet(QStringLiteral("新片段"), QStringLiteral("true"))).isEmpty(),
              QStringLiteral("坏文件之后仍能新增"));
        SnippetStore reloaded(badPath);
        check(reloaded.snippets().size() == 1, QStringLiteral("覆盖坏文件后能读回"));
    }

    // ── 缺 id 的手工文件：补 id，不变成删不掉的幽灵 ──
    {
        const QString manualPath = dir.filePath(QStringLiteral("manual.json"));
        {
            QFile file(manualPath);
            file.open(QIODevice::WriteOnly);
            file.write(R"({"version":1,"snippets":[{"name":"手写","command":"uptime"}]})");
        }
        SnippetStore store(manualPath);
        check(store.snippets().size() == 1 && !store.snippets().first().id.isEmpty(),
              QStringLiteral("缺 id 自动补一个"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
