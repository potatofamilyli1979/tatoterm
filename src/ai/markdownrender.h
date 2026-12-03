#pragma once

#include <QColor>
#include <QString>

// AI 回答的 Markdown → QTextEdit 能吃的 HTML 子集渲染。
//
// 为什么不用 QTextDocument::setMarkdown()：那个会把整篇解析成一个文档，样式
// 来自文档默认字体，深浅色主题、角色标签、代码块底色都不好控制；而聊天是
// "每来一小段就重绘一次"的增量场景，自己按行渲染更直接。这里覆盖模型实际
// 会用到的子集：标题、段落、无序/有序列表、围栏代码块、行内代码、粗体/斜体、
// 链接、引用、分隔线。没有覆盖的（表格、嵌套列表、图片）按普通段落降级。
namespace markdownrender
{
struct Style
{
    QColor text;
    QColor muted;
    QColor accent;
    QColor codeBackground;
    QColor codeBorder;
    QString monoFamily;
};

// 纯函数，方便单测（tools/unit-tests/ai_markdown.cpp）。输入输出都是 UTF-8
// 文本；未闭合的 ``` 按"代码块延续到结尾"处理（流式输出时会遇到）。
QString toHtml(const QString &markdown, const Style &style);
} // namespace markdownrender
