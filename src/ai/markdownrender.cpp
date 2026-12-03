#include "ai/markdownrender.h"

#include <QRegularExpression>
#include <QStringList>

namespace
{
QString escapeHtml(const QString &text)
{
    return text.toHtmlEscaped();
}

// 行内格式：先抠出行内代码（避免里面的 ** / [ ] 被当成格式），再处理链接、
// 粗体、斜体，最后把代码放回去。
QString inlineFormat(const QString &raw, const markdownrender::Style &style)
{
    QString text = escapeHtml(raw);

    QStringList codes;
    QString masked;
    masked.reserve(text.size());
    for (int i = 0; i < text.size();) {
        if (text.at(i) == QLatin1Char('`')) {
            int run = 0;
            while (i + run < text.size() && text.at(i + run) == QLatin1Char('`'))
                ++run;
            const QString fence(run, QLatin1Char('`'));
            const int end = text.indexOf(fence, i + run);
            if (end > 0) {
                codes << text.mid(i + run, end - i - run);
                masked += QChar(1);
                masked += QString::number(codes.size() - 1);
                masked += QChar(2);
                i = end + run;
                continue;
            }
        }
        masked += text.at(i);
        ++i;
    }

    // 链接（只认 http/https，避免把普通方括号当链接）。
    static const QRegularExpression linkRe(
        QStringLiteral(R"(\[([^\]]+)\]\((https?://[^)\s]+)\))"));
    masked.replace(linkRe,
                   QStringLiteral("<a href=\"\\2\" style=\"color:%1;\">\\1</a>").arg(style.accent.name()));

    // 粗体在前、斜体在后，** 不会被当成两个 *。
    static const QRegularExpression boldRe(QStringLiteral(R"(\*\*([^*\n]+)\*\*)"));
    masked.replace(boldRe, QStringLiteral("<b>\\1</b>"));
    static const QRegularExpression italicRe(QStringLiteral(R"((^|[^*])\*([^*\n]+)\*)"));
    masked.replace(italicRe, QStringLiteral("\\1<i>\\2</i>"));
    // 下划线斜体只处理两侧是空白/中文的情况，避免误伤 snake_case。
    static const QRegularExpression underscoreRe(QStringLiteral(R"((^|\s)_([^_\n]+)_(?=\s|$|[，。；：！？]))"));
    masked.replace(underscoreRe, QStringLiteral("\\1<i>\\2</i>"));

    const QString codeStyle = QStringLiteral("font-family:'%1'; background:%2; color:%3;")
                                  .arg(style.monoFamily, style.codeBackground.name(), style.text.name());
    for (int i = 0; i < codes.size(); ++i) {
        const QString token = QString(QChar(1)) + QString::number(i) + QChar(2);
        masked.replace(token, QStringLiteral("<span style=\"%1\">%2</span>").arg(codeStyle, codes.at(i)));
    }
    return masked;
}


QStringList splitTableRow(const QString &line)
{
    QString text = line.trimmed();
    if (text.startsWith(QLatin1Char('|')))
        text.remove(0, 1);
    if (text.endsWith(QLatin1Char('|')))
        text.chop(1);
    QStringList cells;
    QString current;
    bool inCode = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('\\') && i + 1 < text.size() && text.at(i + 1) == QLatin1Char('|')) {
            current += QLatin1Char('|');
            ++i;
            continue;
        }
        if (c == QLatin1Char('`'))
            inCode = !inCode;
        if (c == QLatin1Char('|') && !inCode) {
            cells << current.trimmed();
            current.clear();
            continue;
        }
        current += c;
    }
    cells << current.trimmed();
    return cells;
}

bool isTableSeparator(const QStringList &cells)
{
    static const QRegularExpression cellRe(QStringLiteral(R"(^:?-{3,}:?$)"));
    for (const QString &cell : cells) {
        if (!cellRe.match(cell).hasMatch())
            return false;
    }
    return !cells.isEmpty();
}

QString cellAlign(const QString &separatorCell)
{
    const bool left = separatorCell.startsWith(QLatin1Char(':'));
    const bool right = separatorCell.endsWith(QLatin1Char(':'));
    if (left && right)
        return QStringLiteral("center");
    if (right)
        return QStringLiteral("right");
    return QStringLiteral("left");
}

QString codeBlockHtml(const QStringList &lines, const markdownrender::Style &style)
{
    QString body;
    for (const QString &line : lines) {
        QString escaped = escapeHtml(line);
        // 保留行首缩进：QTextEdit 的富文本会把连续空格压成一个。
        QString indent;
        int i = 0;
        while (i < escaped.size() && escaped.at(i) == QLatin1Char(' ')) {
            indent += QStringLiteral("&nbsp;");
            ++i;
        }
        body += indent + escaped.mid(i);
        body += QStringLiteral("<br>");
    }
    if (body.endsWith(QStringLiteral("<br>")))
        body.chop(4);
    return QStringLiteral("<p style=\"margin:6px 0; padding:6px 8px; background:%1;"
                          " border-left:2px solid %2; font-family:'%3'; color:%4;\">%5</p>")
        .arg(style.codeBackground.name(), style.codeBorder.name(), style.monoFamily, style.text.name(), body);
}
} // namespace

QString markdownrender::toHtml(const QString &markdown, const Style &style)
{
    QString html;
    QStringList paragraph;
    QStringList listItems;
    int listKind = 0; // 0=无 1=ul 2=ol
    QStringList codeLines;
    bool inCode = false;

    auto flushParagraph = [&]() {
        if (paragraph.isEmpty())
            return;
        QStringList formatted;
        for (const QString &line : paragraph)
            formatted << inlineFormat(line, style);
        html += QStringLiteral("<p style=\"margin:4px 0; color:%1;\">%2</p>")
                    .arg(style.text.name(), formatted.join(QStringLiteral("<br>")));
        paragraph.clear();
    };
    auto flushList = [&]() {
        if (listItems.isEmpty())
            return;
        const QString tag = listKind == 2 ? QStringLiteral("ol") : QStringLiteral("ul");
        html += QStringLiteral("<%1 style=\"margin:4px 0 4px 16px; color:%2;\">").arg(tag, style.text.name());
        for (const QString &item : listItems)
            html += QStringLiteral("<li>%1</li>").arg(inlineFormat(item, style));
        html += QStringLiteral("</%1>").arg(tag);
        listItems.clear();
        listKind = 0;
    };
    auto flushCode = [&]() {
        html += codeBlockHtml(codeLines, style);
        codeLines.clear();
        inCode = false;
    };

    const QStringList lines = markdown.split(QLatin1Char('\n'));
    static const QRegularExpression headingRe(QStringLiteral(R"(^(#{1,6})\s+(.*)$)"));
    static const QRegularExpression ulRe(QStringLiteral(R"(^\s*[-*+]\s+(.*)$)"));
    static const QRegularExpression olRe(QStringLiteral(R"(^\s*\d+[.)]\s+(.*)$)"));
    static const QRegularExpression quoteRe(QStringLiteral(R"(^\s*>\s?(.*)$)"));

    for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
        const QString line = lines.at(lineIndex);

        // 围栏代码块：开/合都切换状态；代码块内部不做任何格式解析。
        if (line.trimmed().startsWith(QLatin1String("```"))) {
            if (inCode) {
                flushCode();
            } else {
                flushParagraph();
                flushList();
                inCode = true;
                codeLines.clear();
            }
            continue;
        }
        if (inCode) {
            codeLines << line;
            continue;
        }

        if (line.trimmed().isEmpty()) {
            flushParagraph();
            flushList();
            continue;
        }

        // GitHub 表格：`| a | b |` 后面紧跟 `|---|:--:|` 才算，否则按普通段落。
        if (line.trimmed().startsWith(QLatin1Char('|')) && lineIndex + 1 < lines.size()) {
            const QStringList header = splitTableRow(line);
            const QStringList separator = splitTableRow(lines.at(lineIndex + 1));
            if (separator.size() == header.size() && isTableSeparator(separator)) {
                flushParagraph();
                flushList();
                html += QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"5\""
                                       " style=\"border-collapse:collapse; border-color:%1; margin:6px 0;\">")
                            .arg(style.muted.name());
                auto appendRow = [&](const QStringList &cells, bool headerRow) {
                    html += QStringLiteral("<tr>");
                    for (int c = 0; c < header.size(); ++c) {
                        const QString tag = headerRow ? QStringLiteral("th") : QStringLiteral("td");
                        const QString align = cellAlign(separator.value(c));
                        html += QStringLiteral("<%1 align=\"%2\"%3 style=\"padding:4px 6px; color:%4;\">%5</%1>")
                                    .arg(tag, align,
                                         headerRow ? QStringLiteral(" bgcolor=\"%1\"").arg(style.codeBackground.name())
                                                   : QString(),
                                         style.text.name(), inlineFormat(cells.value(c), style));
                    }
                    html += QStringLiteral("</tr>");
                };
                appendRow(header, true);
                int row = lineIndex + 2;
                for (; row < lines.size(); ++row) {
                    if (!lines.at(row).trimmed().startsWith(QLatin1Char('|')))
                        break;
                    QStringList cells = splitTableRow(lines.at(row));
                    while (cells.size() < header.size())
                        cells << QString();
                    appendRow(cells, false);
                }
                html += QStringLiteral("</table>");
                lineIndex = row - 1; // 外层 ++ 后指向表格后的第一行
                continue;
            }
        }

        const QRegularExpressionMatch heading = headingRe.match(line);
        if (heading.hasMatch()) {
            flushParagraph();
            flushList();
            const int level = heading.captured(1).size();
            const int size = level == 1 ? 17 : level == 2 ? 15 : level == 3 ? 14 : 13;
            html += QStringLiteral("<p style=\"margin:10px 0 4px; font-size:%1px; font-weight:600; color:%2;\">%3</p>")
                        .arg(QString::number(size), style.text.name(), inlineFormat(heading.captured(2), style));
            continue;
        }

        if (line.trimmed() == QLatin1String("---") || line.trimmed() == QLatin1String("***")) {
            flushParagraph();
            flushList();
            html += QStringLiteral("<hr style=\"border:none; border-top:1px solid %1;\">").arg(style.muted.name());
            continue;
        }

        if (const auto ul = ulRe.match(line); ul.hasMatch()) {
            flushParagraph();
            if (listKind != 1) {
                flushList();
                listKind = 1;
            }
            listItems << ul.captured(1);
            continue;
        }
        if (const auto ol = olRe.match(line); ol.hasMatch()) {
            flushParagraph();
            if (listKind != 2) {
                flushList();
                listKind = 2;
            }
            listItems << ol.captured(1);
            continue;
        }

        if (const auto quote = quoteRe.match(line); quote.hasMatch()) {
            flushParagraph();
            flushList();
            html += QStringLiteral("<p style=\"margin:4px 0; padding-left:8px; border-left:2px solid %1; color:%2;\">%3</p>")
                        .arg(style.muted.name(), style.muted.name(), inlineFormat(quote.captured(1), style));
            continue;
        }

        // 普通段落行：前面如果有列表项，先收掉列表。
        flushList();
        paragraph << line;
    }

    if (inCode)
        flushCode(); // 流式输出时最后一个 ``` 还没到
    flushParagraph();
    flushList();
    return html;
}
