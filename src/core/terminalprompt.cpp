#include "core/terminalprompt.h"

#include <QRegularExpression>

namespace terminalprompt
{
QString stripAnsi(const QString &text)
{
    static const QRegularExpression csi(QStringLiteral("\\x1B\\[[0-?]*[ -/]*[@-~]"));
    static const QRegularExpression osc(QStringLiteral("\\x1B\\][^\\x07]*(?:\\x07|\\x1B\\\\)"));
    static const QRegularExpression other(QStringLiteral("\\x1B[@-_]"));
    QString out = text;
    out.remove(osc);
    out.remove(csi);
    out.remove(other);
    return out;
}

Kind detect(const QString &recentOutput)
{
    QString tail = stripAnsi(recentOutput);
    tail.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    tail = tail.trimmed();
    if (tail.isEmpty())
        return Kind::None;
    // 只看最后一段（最多 600 字符），避免历史输出里的 "password" 误报。
    if (tail.size() > 600)
        tail = tail.right(600);
    const QString lower = tail.toLower();

    // apt/dpkg 的交互选择：What would you like to do about it ? 或
    // (Y/I/N/O/D/Z) [默认选项=N] ?。dpkg 的 Y/I/N/O/D/Z 是英文缩写，不随
    // 界面语言翻译，所以这个模式比较稳。
    if (lower.contains(QStringLiteral("what would you like to do about it"))
        || lower.contains(QStringLiteral("y/i/n/o/d/z"))
        || lower.contains(QStringLiteral("默认选项"))
        || lower.contains(QStringLiteral("default option"))) {
        return Kind::Choice;
    }

    static const QRegularExpression confirm(
        QStringLiteral("\\[(?:y/n|n/y)\\]|\\((?:y/n|n/y)\\)|"
                       "do you want to continue|are you sure|proceed\\?|continue\\?"));
    if (confirm.match(lower).hasMatch())
        return Kind::Confirmation;

    static const QRegularExpression password(
        QStringLiteral("(?:password|passphrase|verification code|verification token|"
                       "one-time code|otp|验证码)[^\\n:：]*[:：]\\s*$"));
    if (password.match(lower).hasMatch())
        return Kind::Password;

    if (lower.contains(QStringLiteral("press any key")) || lower.contains(QStringLiteral("hit any key"))
        || lower.contains(QStringLiteral("按任意键")))
        return Kind::Generic;

    return Kind::None;
}

QString label(Kind kind)
{
    switch (kind) {
    case Kind::Confirmation: return QStringLiteral("确认提示");
    case Kind::Choice: return QStringLiteral("选项确认");
    case Kind::Password: return QStringLiteral("密码/验证码");
    case Kind::Generic: return QStringLiteral("等待按键");
    case Kind::None: break;
    }
    return {};
}
} // namespace terminalprompt
