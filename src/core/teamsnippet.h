#pragma once

#include <QString>
#include <QStringList>

#include "core/snippet.h"

// 团队共享片段（P2-3）的载体：一篇共享到团队的知识库文档。
//
// 为什么复用知识库而不是新开一套服务端表：
//  - 知识库已经有团队共享范围、权限现算、同步/冲突/审计这一整套；
//  - 片段正文是一段命令，做成一篇 markdown 文档天然可读、可搜索、可讨论；
//  - 不需要服务端升级，团队里旧版本客户端至少还能当普通文档看。
//
// 约定：KB 文档 tags 里带 "tatoterm-snippet"，正文里放一个 ```snippet JSON
// 块。读取端只认带 marker 的文档，不会把普通知识库文档误当片段。
namespace teamsnippet
{
QString markerTag();

// 生成 KB 文档正文。JSON 里带片段 id/name/description/command/tags。
QString bodyFor(const Snippet &snippet);

// 从 KB 正文解析。fallbackTitle 通常是文档标题，fallbackTags 是 KB 文档
// tags（会去掉 marker）。结构不合法（没有 snippet 块/JSON 坏了/command
// 为空）返回 false。
bool parseBody(const QString &body, const QString &fallbackTitle, const QStringList &fallbackTags,
               Snippet *snippet, QString *error = nullptr);
} // namespace teamsnippet
