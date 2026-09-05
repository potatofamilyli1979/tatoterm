#pragma once

#include <QSyntaxHighlighter>
#include <QVector>
#include <QRegularExpression>

// 移植自 /home/david/MdNote/src/MarkdownHighlighter.{h,cpp}——源码模式(纯文本)
// 用的轻量高亮，不是完整 CommonMark 解析器，够看清标题/加粗/斜体/行内代码/
// 引用/链接/列表/围栏代码块就行。
class MarkdownHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT

public:
    explicit MarkdownHighlighter(QTextDocument *parent = nullptr);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Rule
    {
        QRegularExpression pattern;
        QTextCharFormat format;
    };

    QVector<Rule> m_rules;
    QTextCharFormat m_codeBlockFormat;
    QRegularExpression m_codeFenceStart;
};
