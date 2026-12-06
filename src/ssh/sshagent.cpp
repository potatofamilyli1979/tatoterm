#include "ssh/sshagent.h"

#include <QCoreApplication>
#include <QProcess>
#include <QRegularExpression>

namespace sshagent
{
bool isHardwareKeyType(const QString &type)
{
    return type.startsWith(QLatin1String("sk-ssh-")) || type.startsWith(QLatin1String("sk-ecdsa-"));
}

QVector<SshAgentKey> parseKeyList(const QString &output)
{
    QVector<SshAgentKey> keys;
    const QStringList lines = output.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const QStringList fields = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (fields.size() < 2)
            continue;
        SshAgentKey key;
        key.type = fields.at(0);
        key.publicKey = line;
        key.comment = fields.mid(2).join(QLatin1Char(' '));
        key.hardware = isHardwareKeyType(key.type);
        keys.append(key);
    }
    return keys;
}

QVector<SshAgentKey> listKeys(QString *error)
{
    if (error != nullptr)
        error->clear();
    QProcess add;
    add.start(QStringLiteral("ssh-add"), {QStringLiteral("-L")});
    if (!add.waitForStarted(2000) || !add.waitForFinished(3000)) {
        if (error != nullptr)
            *error = QCoreApplication::translate("SshAgent", "无法运行 ssh-add（系统没有 OpenSSH 客户端？）");
        return {};
    }
    if (add.exitCode() != 0) {
        const QString stderrText = QString::fromUtf8(add.readAllStandardError()).trimmed();
        // "The agent has no identities." 是正常状态，不是错误。
        if (stderrText.contains(QLatin1String("no identities"), Qt::CaseInsensitive))
            return {};
        if (error != nullptr) {
            *error = stderrText.isEmpty()
                         ? QCoreApplication::translate("SshAgent", "ssh-agent 不可用（SSH_AUTH_SOCK 没有设置？）")
                         : stderrText;
        }
        return {};
    }
    QVector<SshAgentKey> keys = parseKeyList(QString::fromUtf8(add.readAllStandardOutput()));
    // 逐把算指纹；agent 里一般只有个位数，多起几个 ssh-keygen 可以接受。
    for (SshAgentKey &key : keys) {
        QProcess keygen;
        keygen.start(QStringLiteral("ssh-keygen"), {QStringLiteral("-lf"), QStringLiteral("-")});
        if (!keygen.waitForStarted(1000)) {
            break;
        }
        keygen.write(key.publicKey.toUtf8() + '\n');
        keygen.closeWriteChannel();
        if (!keygen.waitForFinished(2000) || keygen.exitCode() != 0)
            continue;
        const QString output = QString::fromUtf8(keygen.readAllStandardOutput());
        static const QRegularExpression fingerprintPattern(QStringLiteral("(SHA256:[A-Za-z0-9+/=]+)"));
        const QRegularExpressionMatch match = fingerprintPattern.match(output);
        if (match.hasMatch())
            key.fingerprint = match.captured(1);
    }
    return keys;
}
} // namespace sshagent
