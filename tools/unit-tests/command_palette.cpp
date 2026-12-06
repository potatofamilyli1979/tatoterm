// 全局命令面板的结果合并/过滤/排序（P1-2 的底层）。
//
// buildPaletteEntries() 是纯函数：连接、知识库文档、动作三路来源合并成一张
// 带分数的列表，面板只负责画。这里不构造 QWidget，直接喂数据。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/command_palette.cpp /tmp/command_palette
//   QT_QPA_PLATFORM=offscreen /tmp/command_palette
#include <QCoreApplication>
#include <QHash>
#include <cstdio>

#include "app/paletteentries.h"

static int g_failures = 0;
static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static ConnectionProfile profile(qint64 id, const QString &name, const QString &host, ConnectionProtocol proto,
                                 qint64 groupId, const QStringList &tags = {})
{
    ConnectionProfile p;
    p.id = id;
    p.name = name;
    p.host = host;
    p.port = 22;
    p.username = QStringLiteral("david");
    p.protocol = proto;
    p.groupId = groupId;
    p.tags = tags;
    return p;
}

static KbDocument doc(const QString &id, const QString &title, const QString &category, const QStringList &tags,
                      qint64 updatedAt, const QString &summary = QString())
{
    KbDocument d;
    d.id = id;
    d.title = title;
    d.categoryPath = category;
    d.tags = tags;
    d.updatedAt = updatedAt;
    d.summary = summary;
    return d;
}

static bool hasTitle(const QVector<PaletteEntry> &entries, const QString &title)
{
    for (const PaletteEntry &e : entries) {
        if (e.title == title)
            return true;
    }
    return false;
}

static int indexOfTitle(const QVector<PaletteEntry> &entries, const QString &title)
{
    for (int i = 0; i < entries.size(); ++i) {
        if (entries.at(i).title == title)
            return i;
    }
    return -1;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QHash<qint64, QString> groups;
    groups.insert(1, QStringLiteral("prod"));
    groups.insert(2, QStringLiteral("lab"));

    const QVector<ConnectionProfile> profiles = {
        profile(1, QStringLiteral("web-01"), QStringLiteral("10.0.0.1"), ConnectionProtocol::Ssh, 1,
                {QStringLiteral("nginx")}),
        profile(2, QStringLiteral("db-01"), QStringLiteral("10.0.0.2"), ConnectionProtocol::Ssh, 1),
        profile(3, QStringLiteral("lab-vnc"), QStringLiteral("10.0.9.9"), ConnectionProtocol::Vnc, 2),
    };
    const QVector<KbDocument> docs = {
        doc(QStringLiteral("d1"), QStringLiteral("k8s 排障笔记"), QStringLiteral("排障笔记/k8s"),
            {QStringLiteral("k8s")}, 3000, QStringLiteral("Pod 起不来先看 events")),
        doc(QStringLiteral("d2"), QStringLiteral("web 上线检查"), QStringLiteral("运维/web"),
            {QStringLiteral("nginx")}, 2000),
        doc(QStringLiteral("d3"), QStringLiteral("旧笔记"), QStringLiteral("其它"), {}, 1000),
    };
    const QVector<PaletteAction> actions = {
        {QStringLiteral("local-terminal"), QStringLiteral("新建本地终端"), QStringLiteral("开一个 shell")},
        {QStringLiteral("settings"), QStringLiteral("打开设置…"), QString()},
    };
    QVector<Snippet> snippets;
    {
        Snippet a;
        a.id = QStringLiteral("s1");
        a.name = QStringLiteral("看磁盘");
        a.command = QStringLiteral("df -h /");
        a.tags = {QStringLiteral("ops")};
        a.updatedAt = 9000;
        Snippet b;
        b.id = QStringLiteral("s2");
        b.name = QStringLiteral("追日志");
        b.command = QStringLiteral("tail -f {{path:/var/log/syslog}}");
        b.tags = {QStringLiteral("logs")};
        b.updatedAt = 8000;
        snippets = {a, b};
    }

    // 空查询：动作排最前（命令面板首先是启动器），然后是连接，最后是最近文档。
    {
        const QVector<PaletteEntry> entries = buildPaletteEntries(QString(), profiles, groups, docs, snippets, actions);
        check(!entries.isEmpty(), QStringLiteral("空查询有默认列表"));
        check(entries.first().kind == PaletteEntryKind::Action, QStringLiteral("空查询第一条是动作"),
              entries.isEmpty() ? QString() : entries.first().title);
        check(hasTitle(entries, QStringLiteral("web-01")) && hasTitle(entries, QStringLiteral("db-01")),
              QStringLiteral("空查询列出全部连接"));
        check(hasTitle(entries, QStringLiteral("k8s 排障笔记")), QStringLiteral("空查询列出最近文档"));
        const int d1 = indexOfTitle(entries, QStringLiteral("k8s 排障笔记"));
        const int d2 = indexOfTitle(entries, QStringLiteral("web 上线检查"));
        check(d1 >= 0 && d2 >= 0 && d1 < d2, QStringLiteral("文档按更新时间倒序"));
        check(entries.first().kind == PaletteEntryKind::Action
                  && indexOfTitle(entries, QStringLiteral("web-01")) > 0,
              QStringLiteral("动作排在连接前面"));
        const int snippetIndex = indexOfTitle(entries, QStringLiteral("看磁盘"));
        check(snippetIndex > 0 && snippetIndex < indexOfTitle(entries, QStringLiteral("web-01")),
              QStringLiteral("片段排在连接前面"));
    }

    // 名字开头命中的连接要排在"主机/Tag 命中"的前面。
    {
        const QVector<PaletteEntry> entries = buildPaletteEntries(QStringLiteral("web"), profiles, groups, docs, snippets, actions);
        const int byName = indexOfTitle(entries, QStringLiteral("web-01"));
        const int byDoc = indexOfTitle(entries, QStringLiteral("web 上线检查"));
        check(byName >= 0, QStringLiteral("搜 web 命中连接名"));
        check(byDoc >= 0, QStringLiteral("搜 web 命中知识库标题"));
        check(byName >= 0 && byDoc >= 0 && byName < byDoc, QStringLiteral("连接名命中排在文档前面"));
        check(!hasTitle(entries, QStringLiteral("db-01")), QStringLiteral("不相关的连接被过滤掉"));
    }

    // 结构化过滤：只给 group:/proto: 时，动作和文档不参与（没有自由词）。
    {
        const QVector<PaletteEntry> entries =
            buildPaletteEntries(QStringLiteral("group:prod"), profiles, groups, docs, snippets, actions);
        check(!entries.isEmpty(), QStringLiteral("group:prod 有结果"));
        bool allConnections = true;
        for (const PaletteEntry &e : entries) {
            if (e.kind != PaletteEntryKind::Connection)
                allConnections = false;
        }
        check(allConnections, QStringLiteral("group:prod 只返回连接"));
        check(hasTitle(entries, QStringLiteral("web-01")) && hasTitle(entries, QStringLiteral("db-01")),
              QStringLiteral("prod 组两条都在"));
        check(!hasTitle(entries, QStringLiteral("lab-vnc")), QStringLiteral("lab 组被过滤"));
    }

    {
        const QVector<PaletteEntry> entries =
            buildPaletteEntries(QStringLiteral("proto:vnc"), profiles, groups, docs, snippets, actions);
        check(entries.size() == 1 && entries.first().title == QStringLiteral("lab-vnc"),
              QStringLiteral("proto:vnc 只命中 VNC 连接"));
    }

    // 文档的分类/标签/摘要也能命中。
    {
        const QVector<PaletteEntry> entries =
            buildPaletteEntries(QStringLiteral("nginx"), profiles, groups, docs, snippets, actions);
        check(hasTitle(entries, QStringLiteral("web-01")), QStringLiteral("nginx 命中连接标签"));
        check(hasTitle(entries, QStringLiteral("web 上线检查")), QStringLiteral("nginx 命中文档标签"));
    }

    // 片段按命令正文也能搜到（"df" 只存在于命令里）。
    {
        const QVector<PaletteEntry> entries =
            buildPaletteEntries(QStringLiteral("df -h"), profiles, groups, docs, snippets, actions);
        check(entries.size() == 1 && entries.first().kind == PaletteEntryKind::Snippet
                  && entries.first().title == QStringLiteral("看磁盘"),
              QStringLiteral("搜命令正文命中片段"));
    }

    // 无匹配就是空列表，不硬塞东西。
    {
        const QVector<PaletteEntry> entries =
            buildPaletteEntries(QStringLiteral("zzz-nothing"), profiles, groups, docs, snippets, actions);
        check(entries.isEmpty(), QStringLiteral("无匹配时返回空"));
    }

    // 上限：80 条，别让几万条连接把 QListWidget 灌爆。
    {
        QVector<ConnectionProfile> many;
        for (int i = 0; i < 200; ++i)
            many.append(profile(i + 1, QStringLiteral("host-%1").arg(i), QStringLiteral("10.1.0.%1").arg(i),
                                ConnectionProtocol::Ssh, 1));
        const QVector<PaletteEntry> entries = buildPaletteEntries(QString(), many, groups, {}, {}, {});
        check(entries.size() == 80, QStringLiteral("结果截断到 80 条"), QString::number(entries.size()));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
