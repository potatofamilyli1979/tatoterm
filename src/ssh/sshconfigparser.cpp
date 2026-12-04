#include "ssh/sshconfigparser.h"

#include <QDir>
#include <QRegularExpression>

namespace
{
QString unquote(QString value)
{
    if (value.size() >= 2
        && ((value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
            || (value.startsWith(QLatin1Char('\'')) && value.endsWith(QLatin1Char('\''))))) {
        value = value.mid(1, value.size() - 2);
    }
    return value.trimmed();
}

QString stripComment(const QString &line)
{
    bool inQuote = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (c == QLatin1Char('"'))
            inQuote = !inQuote;
        else if (c == QLatin1Char('#') && !inQuote)
            return line.left(i);
    }
    return line;
}

bool splitOption(const QString &line, QString *key, QString *value)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty())
        return false;
    const int equal = trimmed.indexOf(QLatin1Char('='));
    if (equal > 0) {
        *key = trimmed.left(equal).trimmed().toLower();
        *value = unquote(trimmed.mid(equal + 1));
        return true;
    }
    static const QRegularExpression spaceRe(QStringLiteral("\\s+"));
    const int space = trimmed.indexOf(spaceRe);
    if (space > 0) {
        *key = trimmed.left(space).toLower();
        *value = unquote(trimmed.mid(space + 1));
        return true;
    }
    *key = trimmed.toLower();
    value->clear();
    return true;
}
} // namespace

QString sshconfigparser::defaultConfigPath()
{
    return QDir::homePath() + QStringLiteral("/.ssh/config");
}

QVector<SshConfigHost> sshconfigparser::parse(const QString &text, const QString &homeDir)
{
    QVector<SshConfigHost> hosts;
    QVector<int> current; // 当前 Host 块对应的 hosts 下标
    static const QRegularExpression spaceRe(QStringLiteral("\\s+"));

    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = stripComment(rawLine).trimmed();
        if (line.isEmpty())
            continue;
        QString key;
        QString value;
        if (!splitOption(line, &key, &value))
            continue;

        if (key == QLatin1String("host")) {
            current.clear();
            const QStringList aliases = value.split(spaceRe, Qt::SkipEmptyParts);
            for (const QString &alias : aliases) {
                // 通配块（Host *、Host *.example、!bad）不生成导入项。
                if (alias.isEmpty() || alias.contains(QLatin1Char('*')) || alias.contains(QLatin1Char('?'))
                    || alias.startsWith(QLatin1Char('!'))) {
                    continue;
                }
                SshConfigHost host;
                host.alias = alias;
                host.hostName = alias;
                hosts.append(host);
                current.append(hosts.size() - 1);
            }
            continue;
        }
        if (key == QLatin1String("match") || key == QLatin1String("include"))
            continue;
        if (current.isEmpty())
            continue;

        for (int index : current) {
            SshConfigHost &host = hosts[index];
            if (key == QLatin1String("hostname"))
                host.hostName = value;
            else if (key == QLatin1String("user"))
                host.user = value;
            else if (key == QLatin1String("port")) {
                bool ok = false;
                const int port = value.toInt(&ok);
                if (ok && port > 0 && port <= 65535)
                    host.port = port;
            } else if (key == QLatin1String("identityfile")) {
                QString path = value;
                if (path.startsWith(QLatin1String("~/")))
                    path = homeDir + path.mid(1);
                else if (path == QLatin1String("~"))
                    path = homeDir;
                host.identityFile = path;
            } else if (key == QLatin1String("proxyjump")) {
                if (value.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0)
                    host.proxyJump = value;
            }
        }
    }
    return hosts;
}
