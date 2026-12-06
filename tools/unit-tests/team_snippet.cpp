// 团队片段载体（P2-3）：Snippet ↔ 共享知识库文档正文。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/team_snippet.cpp /tmp/team_snippet
//   QT_QPA_PLATFORM=offscreen /tmp/team_snippet
#include <QCoreApplication>
#include <cstdio>

#include "core/teamsnippet.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Snippet snippet;
    snippet.id = QStringLiteral("abc");
    snippet.name = QStringLiteral("重启 nginx");
    snippet.description = QStringLiteral("先配置检查再 reload");
    snippet.command = QStringLiteral("nginx -t && systemctl reload nginx");
    snippet.tags = {QStringLiteral("nginx"), QStringLiteral("prod")};

    check(teamsnippet::markerTag() == QStringLiteral("tatoterm-snippet"),
          QStringLiteral("marker 固定"));
    const QString body = teamsnippet::bodyFor(snippet);
    check(body.contains(QStringLiteral("```snippet")) && body.contains(QStringLiteral("nginx -t")),
          QStringLiteral("正文含 snippet JSON 和命令"));

    Snippet parsed;
    QString error;
    check(teamsnippet::parseBody(body, QStringLiteral("fallback"), {QStringLiteral("x")}, &parsed, &error),
          QStringLiteral("roundtrip 解析"), error);
    check(parsed.id == snippet.id && parsed.name == snippet.name && parsed.command == snippet.command
              && parsed.description == snippet.description && parsed.tags == snippet.tags,
          QStringLiteral("roundtrip 字段一致"));

    // 缺字段时用文档标题/标签兜底。
    const QString minimal = QStringLiteral(
        "```snippet\n{\"command\":\"uptime\",\"tags\":[\"ops\"],\"id\":\"id-1\"}\n```");
    check(teamsnippet::parseBody(minimal, QStringLiteral("查看负载"), {QStringLiteral("tatoterm-snippet")},
                                 &parsed, &error),
          QStringLiteral("最小 JSON + 标题兜底"), error);
    check(parsed.name == QStringLiteral("查看负载") && parsed.tags == QStringList{QStringLiteral("ops")},
          QStringLiteral("名称/标签兜底"));

    check(!teamsnippet::parseBody(QStringLiteral("没有代码块"), QStringLiteral("x"), {}, &parsed, &error),
          QStringLiteral("没有 snippet 块被拒绝"), error);
    check(!teamsnippet::parseBody(QStringLiteral("```snippet\n{bad json}\n```"), QStringLiteral("x"), {},
                                  &parsed, &error),
          QStringLiteral("坏 JSON 被拒绝"), error);
    check(!teamsnippet::parseBody(QStringLiteral("```snippet\n{\"name\":\"x\",\"command\":\"\"}\n```"),
                                  QStringLiteral("x"), {}, &parsed, &error),
          QStringLiteral("空命令被拒绝"), error);

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
