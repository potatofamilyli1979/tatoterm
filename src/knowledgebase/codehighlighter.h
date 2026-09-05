#pragma once

#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QRegularExpression>
#include <QHash>
#include <QString>
#include <QColor>

// 移植自 /home/david/MdNote/src/CodeHighlighter.{h,cpp}——普通模式(富文本)里
// 围栏代码块的关键字/字符串/注释/数字着色，不是真正的语言解析器，关键字表+
// 几条共享正则，够用就好。
//
// kLanguageProperty 由 KbEditorView 的后处理(仿 mdnote
// EditorArea::postProcessNormalDocument())打在每个代码行的 QTextBlockFormat
// 上，highlightBlock() 只处理带这个属性的行，没打的行完全不碰。
namespace CodeBlockChrome
{
// 代码块背景固定用深色，不跟随应用深浅色主题——里面的文字颜色是配这个固定
// 背景调的，浅色模式下如果背景跟着变浅，文字对比度就不对了；跟终端墨底
// (theme::accent900())是完全独立的两套颜色语义，纯粹碰巧数值接近。
inline const QColor kBackground(30, 30, 30);
constexpr qreal kVerticalPadding = 20.0;
} // namespace CodeBlockChrome

class CodeHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT

public:
    static constexpr int kLanguageProperty = QTextFormat::UserProperty + 1;

    explicit CodeHighlighter(QTextDocument *parent = nullptr);

protected:
    void highlightBlock(const QString &text) override;

private:
    static QString normalizeLanguage(const QString &raw);

    QTextCharFormat m_keywordFormat;
    QTextCharFormat m_stringFormat;
    QTextCharFormat m_commentFormat;
    QTextCharFormat m_numberFormat;
    QRegularExpression m_numberPattern;
    QRegularExpression m_stringPattern;
    QHash<QString, QRegularExpression> m_keywordPatterns;
    QHash<QString, QString> m_lineComments;
};
