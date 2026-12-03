// AI 回答的 Markdown 渲染（src/ai/markdownrender.cpp）。
//
// 之前聊天区是把模型输出原样 insertPlainText，于是 `## 原因`、```bash 围栏、
// **粗体** 全都以源码形式堆在屏幕上。现在按行渲染成 QTextEdit 能吃的 HTML 子集。
//
// 这里测的是纯函数：给定 Markdown，断言输出里**有渲染后的结构**、**没有残留的
// Markdown 标记**，以及最容易出事的 HTML 转义（模型偶尔会输出 <script>）。
// 流式输出时围栏可能还没闭合，未闭合的 ``` 必须按"代码块延续到结尾"渲染，
// 否则每来一段就会在"代码块 → 普通段落"之间闪一下。
//
// 跑法：
//   bash tools/build_against_app.sh tools/unit-tests/ai_markdown.cpp /tmp/ai_markdown
//   QT_QPA_PLATFORM=offscreen /tmp/ai_markdown
#include <QCoreApplication>
#include <cstdio>

#include "ai/markdownrender.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static markdownrender::Style testStyle()
{
    markdownrender::Style style;
    style.text = QColor(0x22, 0x22, 0x22);
    style.muted = QColor(0x77, 0x77, 0x77);
    style.accent = QColor(0x41, 0x61, 0x80);
    style.codeBackground = QColor(0xf0, 0xf0, 0xf0);
    style.codeBorder = QColor(0x94, 0xbc, 0xe3);
    style.monoFamily = QStringLiteral("IBM Plex Mono");
    return style;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const markdownrender::Style style = testStyle();

    // 1. 标题：`## 原因` 要变成带 font-weight 的段落，不能把 ## 留在屏幕上。
    {
        const QString html = markdownrender::toHtml(QStringLiteral("## 原因"), style);
        check(html.contains(QStringLiteral("原因")), QStringLiteral("标题文字在"));
        check(!html.contains(QStringLiteral("##")), QStringLiteral("标题标记被吃掉"), html.left(80));
    }

    // 2. 围栏代码块（流式时常见：只有开头，没有结尾）。
    {
        const QString closed =
            markdownrender::toHtml(QStringLiteral("```bash\nfalse\n```"), style);
        check(closed.contains(QStringLiteral("false")), QStringLiteral("代码块内容在"));
        check(!closed.contains(QStringLiteral("```")), QStringLiteral("围栏标记被吃掉"));
        check(closed.contains(QStringLiteral("font-family")), QStringLiteral("代码块用等宽字体"));

        const QString unclosed = markdownrender::toHtml(QStringLiteral("```bash\nfalse; echo $?"), style);
        check(unclosed.contains(QStringLiteral("false; echo $?")), QStringLiteral("未闭合围栏按代码块渲染"));
        check(!unclosed.contains(QStringLiteral("```")), QStringLiteral("未闭合围栏也不残留标记"));
    }

    // 3. 行内代码、粗体。
    {
        const QString html = markdownrender::toHtml(QStringLiteral("`false` 的**唯一作用**就是返回 1"), style);
        check(html.contains(QStringLiteral("<span")), QStringLiteral("行内代码有 span 样式"));
        check(html.contains(QStringLiteral("唯一作用</b>")), QStringLiteral("粗体渲染"));
        check(!html.contains(QLatin1Char('`')), QStringLiteral("反引号被吃掉"));
        check(!html.contains(QStringLiteral("**")), QStringLiteral("粗体标记被吃掉"));
    }

    // 4. 列表与有序列表。
    {
        const QString ul = markdownrender::toHtml(QStringLiteral("- 第一条\n- 第二条"), style);
        check(ul.contains(QStringLiteral("<ul")) && ul.count(QStringLiteral("<li>")) == 2,
              QStringLiteral("无序列表两项"));
        const QString ol = markdownrender::toHtml(QStringLiteral("1. 一\n2. 二"), style);
        check(ol.contains(QStringLiteral("<ol")) && ol.count(QStringLiteral("<li>")) == 2,
              QStringLiteral("有序列表两项"));
    }

    // 5. 链接。
    {
        const QString html = markdownrender::toHtml(QStringLiteral("[文档](https://example.com/a)"), style);
        check(html.contains(QStringLiteral("href=\"https://example.com/a\"")), QStringLiteral("链接 href"));
        check(html.contains(QStringLiteral(">文档</a>")), QStringLiteral("链接文字"));
    }

    // 6. HTML 转义：模型输出里的标签不能当 HTML 执行/吞掉。
    {
        const QString html = markdownrender::toHtml(QStringLiteral("<script>alert(1)</script>"), style);
        check(!html.contains(QStringLiteral("<script>")), QStringLiteral("script 标签被转义"));
        check(html.contains(QStringLiteral("&lt;script&gt;")), QStringLiteral("转义后的 tag 还在"));
    }

    // 7. GitHub 表格。
    {
        const QString html = markdownrender::toHtml(
            QStringLiteral("| 项目 | 状态 |\n|---|---|\n| CPU | 正常 |\n| 磁盘 | `85%` |"), style);
        check(html.contains(QStringLiteral("<table")), QStringLiteral("表格渲染"));
        check(html.contains(QStringLiteral("<th")), QStringLiteral("表头单元格"));
        check(html.count(QStringLiteral("<tr>")) == 3, QStringLiteral("表头 + 两行数据"),
              QString::number(html.count(QStringLiteral("<tr>"))));
        check(!html.contains(QStringLiteral("| 项目 |")), QStringLiteral("表格竖线标记被吃掉"));
        check(html.contains(QStringLiteral("85%")), QStringLiteral("单元格内的行内代码"));

        const QString aligned = markdownrender::toHtml(
            QStringLiteral("| 左 | 中 | 右 |\n|:---|:---:|---:|\n| a | b | c |"), style);
        check(aligned.contains(QStringLiteral("align=\"center\"")), QStringLiteral("居中对齐"));
        check(aligned.contains(QStringLiteral("align=\"right\"")), QStringLiteral("右对齐"));

        // 单元格里的 | 如果被反引号包着，不应该被切成两列。
        const QString pipes = markdownrender::toHtml(
            QStringLiteral("| 命令 | 说明 |\n|---|---|\n| `a | b` | 管道 |"), style);
        check(pipes.count(QStringLiteral("<td")) == 2, QStringLiteral("代码里的竖线不拆列"),
              QString::number(pipes.count(QStringLiteral("<td"))));
    }

    // 8. 引用与分隔线不崩，且标记被吃掉。
    {
        const QString html = markdownrender::toHtml(QStringLiteral("> 引用\n\n---"), style);
        check(html.contains(QStringLiteral("引用")), QStringLiteral("引用内容在"));
        check(!html.contains(QStringLiteral("> 引用")), QStringLiteral("引用标记被吃掉"));
        check(html.contains(QStringLiteral("<hr")), QStringLiteral("分隔线渲染"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
