#include "knowledgebase/markdownexporter.h"

#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextList>
#include <QTextListFormat>
#include <QTextTable>
#include <QTextTableCell>
#include <QTextImageFormat>
#include <QFileInfo>
#include <QStringList>

// 移植自 /home/david/MdNote/src/MarkdownExporter.cpp，逻辑保持一致，仅去掉了
// mdnote 特有的注释噪音，关键取舍原样保留在下面的注释里。

namespace
{

// 反斜杠转义那些在正文里字面出现时会被误读成 markdown 语法的字符——只用在
// 非代码/非图片的文本片段上，行内代码和代码块里的内容必须保持原样。
QString escapeInlineText(const QString &text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar &ch : text) {
        switch (ch.unicode()) {
        case '\\':
        case '`':
        case '*':
        case '_':
        case '[':
        case ']':
        case '<':
        case '>':
            out += QLatin1Char('\\');
            break;
        default:
            break;
        }
        out += ch;
    }
    return out;
}

// 一行正文如果字面上以 markdown 行首标记开头(#/-/+/>/~ 或"1. "这种)，重新
// 读回来会被误判成标题/列表/引用/代码围栏，需要转义行首这一个字符。
QString escapeLeadingMarkup(const QString &content)
{
    if (content.isEmpty())
        return content;
    static const QString leadChars = QStringLiteral("#->+~");
    const QChar first = content.at(0);
    if (leadChars.contains(first))
        return QLatin1Char('\\') + content;
    int i = 0;
    while (i < content.size() && content.at(i).isDigit())
        ++i;
    if (i > 0 && i < content.size() && (content.at(i) == QLatin1Char('.') || content.at(i) == QLatin1Char(')')))
        return content.left(i) + QLatin1Char('\\') + content.mid(i);
    return content;
}

// CommonMark 规则：行内代码的反引号围栏长度要严格大于内容里最长的连续反引号
// 串，否则会被提前闭合。
QString wrapInlineCode(const QString &text)
{
    int longestRun = 0;
    int currentRun = 0;
    for (const QChar &ch : text) {
        if (ch == QLatin1Char('`')) {
            ++currentRun;
            longestRun = qMax(longestRun, currentRun);
        } else {
            currentRun = 0;
        }
    }
    const QString fence(longestRun + 1, QLatin1Char('`'));
    const bool needsPad = text.startsWith(QLatin1Char('`')) || text.endsWith(QLatin1Char('`')) ||
        text.startsWith(QLatin1Char(' ')) || text.endsWith(QLatin1Char(' '));
    const QString pad = needsPad ? QStringLiteral(" ") : QString();
    return fence + pad + text + pad + fence;
}

QString serializeInline(const QTextBlock &block, bool isHeading = false)
{
    QString out;
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fragment = it.fragment();
        if (!fragment.isValid())
            continue;
        const QTextCharFormat fmt = fragment.charFormat();

        if (fmt.isImageFormat()) {
            const QTextImageFormat img = fmt.toImageFormat();
            QString alt = QFileInfo(img.name()).completeBaseName();
            if (alt.isEmpty())
                alt = QStringLiteral("image");
            out += QStringLiteral("![%1](%2)").arg(escapeInlineText(alt), img.name());
            continue;
        }

        const QString text = fragment.text();
        if (text.isEmpty())
            continue;

        if (fmt.fontFixedPitch()) {
            out += wrapInlineCode(text);
            continue;
        }

        QString piece = escapeInlineText(text);
        if (fmt.fontStrikeOut())
            piece = QStringLiteral("~~%1~~").arg(piece);
        if (fmt.fontItalic())
            piece = QStringLiteral("*%1*").arg(piece);
        // 标题文字从 setMarkdown() 读回来时加粗只是渲染效果，源文本里并没有
        // 真的 **，标题这里不重新补一次粗体标记。
        if (fmt.fontWeight() == QFont::Bold && !isHeading)
            piece = QStringLiteral("**%1**").arg(piece);
        if (fmt.isAnchor() && !fmt.anchorHref().isEmpty())
            piece = QStringLiteral("[%1](%2)").arg(piece, fmt.anchorHref());
        out += piece;
    }
    return out;
}

QString serializeTable(QTextTable *table)
{
    QString md;
    const int cols = table->columns();
    for (int row = 0; row < table->rows(); ++row) {
        md += QLatin1Char('|');
        for (int col = 0; col < cols; ++col) {
            const QTextTableCell cell = table->cellAt(row, col);
            QStringList lines;
            for (auto it = cell.begin(); !it.atEnd(); ++it) {
                const QTextBlock block = it.currentBlock();
                if (block.isValid())
                    lines << serializeInline(block, row == 0);
            }
            QString cellText = lines.join(QStringLiteral("<br>"));
            cellText.replace(QLatin1Char('|'), QStringLiteral("\\|"));
            md += QLatin1Char(' ') + cellText + QStringLiteral(" |");
        }
        md += QLatin1Char('\n');
        if (row == 0) {
            md += QLatin1Char('|');
            for (int col = 0; col < cols; ++col)
                md += QStringLiteral(" --- |");
            md += QLatin1Char('\n');
        }
    }
    if (md.endsWith(QLatin1Char('\n')))
        md.chop(1);
    return md;
}

} // namespace

QString exportMarkdown(const QTextDocument *doc)
{
    QStringList blocks;

    QStringList currentListLines;
    QTextList *openList = nullptr;
    QStringList codeLines;
    QString codeLanguage;
    bool inCode = false;

    auto flushList = [&] {
        if (!currentListLines.isEmpty()) {
            blocks << currentListLines.join(QLatin1Char('\n'));
            currentListLines.clear();
        }
        openList = nullptr;
    };
    auto flushCode = [&] {
        if (inCode) {
            const QString fence = QStringLiteral("```");
            blocks << QStringLiteral("%1%2\n%3\n%1").arg(fence, codeLanguage, codeLines.join(QLatin1Char('\n')));
            codeLines.clear();
            codeLanguage.clear();
            inCode = false;
        }
    };

    QTextFrame *root = doc->rootFrame();
    for (auto it = root->begin(); !it.atEnd(); ++it) {
        if (auto *table = qobject_cast<QTextTable *>(it.currentFrame())) {
            flushList();
            flushCode();
            blocks << serializeTable(table);
            continue;
        }

        const QTextBlock block = it.currentBlock();
        if (!block.isValid())
            continue;
        const QTextBlockFormat bfmt = block.blockFormat();

        if (bfmt.hasProperty(QTextFormat::BlockTrailingHorizontalRulerWidth)) {
            flushList();
            flushCode();
            blocks << QStringLiteral("---");
            continue;
        }

        if (bfmt.hasProperty(QTextFormat::BlockCodeFence)) {
            flushList();
            if (!inCode) {
                inCode = true;
                codeLanguage = bfmt.property(QTextFormat::BlockCodeLanguage).toString();
            }
            codeLines << block.text();
            continue;
        }
        flushCode();

        QTextList *list = block.textList();
        if (list) {
            if (list != openList) {
                flushList();
                openList = list;
            }
            const QTextListFormat listFmt = list->format();
            const int depth = qMax(0, listFmt.indent() - 1);
            const QString indent(depth * 4, QLatin1Char(' '));

            QString marker;
            if (listFmt.style() == QTextListFormat::ListDecimal)
                marker = QStringLiteral("%1.").arg(list->itemNumber(block) + 1);
            else
                marker = QStringLiteral("-");

            QString content = serializeInline(block);
            const auto markerType = bfmt.marker();
            if (markerType == QTextBlockFormat::MarkerType::Checked)
                content = QStringLiteral("[x] ") + content;
            else if (markerType == QTextBlockFormat::MarkerType::Unchecked)
                content = QStringLiteral("[ ] ") + content;

            currentListLines << QStringLiteral("%1%2 %3").arg(indent, marker, content);
            continue;
        }
        flushList();

        const int heading = bfmt.headingLevel();
        const bool isQuote = bfmt.intProperty(QTextFormat::BlockQuoteLevel) > 0;
        QString content = escapeLeadingMarkup(serializeInline(block, heading > 0));

        if (heading > 0)
            blocks << QString(heading, QLatin1Char('#')) + QLatin1Char(' ') + content;
        else if (isQuote)
            blocks << QStringLiteral("> ") + content;
        else
            blocks << content;
    }
    flushList();
    flushCode();

    return blocks.join(QStringLiteral("\n\n"));
}
