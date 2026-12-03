#include "core/hostfacts.h"

#include <QDateTime>
#include <QSet>
#include <QStringList>

namespace
{
QString normalized(const QString &value)
{
    return value.trimmed().toLower();
}
} // namespace

QString hostFamilyForOsId(const QString &osId)
{
    const QString id = normalized(osId);
    if (id.isEmpty())
        return QStringLiteral("other");

    // 用 ID 的集合而不是前缀匹配：`opensuse-leap`、`almalinux` 这类是完整
    // ID，前缀匹配反而容易把不相干的东西吸进来（"ol" 是 Oracle Linux，
    // 用 startsWith 会把 "olpc" 之类也吃进去）。
    static const QSet<QString> debianFamily = {
        QStringLiteral("debian"),   QStringLiteral("ubuntu"),  QStringLiteral("linuxmint"),
        QStringLiteral("kali"),     QStringLiteral("raspbian"), QStringLiteral("deepin"),
        QStringLiteral("uos"),      QStringLiteral("uniontech"), QStringLiteral("elementary"),
        QStringLiteral("pop"),      QStringLiteral("zorin"),   QStringLiteral("mx"),
    };
    static const QSet<QString> rhelFamily = {
        QStringLiteral("rhel"),     QStringLiteral("redhat"),  QStringLiteral("centos"),
        QStringLiteral("rocky"),    QStringLiteral("almalinux"), QStringLiteral("fedora"),
        QStringLiteral("ol"),       QStringLiteral("oracle"),  QStringLiteral("amzn"),
        QStringLiteral("alinux"),   QStringLiteral("alios"),   QStringLiteral("anolis"),
        QStringLiteral("openeuler"), QStringLiteral("opencloudos"), QStringLiteral("tencentos"),
        QStringLiteral("cloudlinux"),
    };
    static const QSet<QString> suseFamily = {
        QStringLiteral("sles"), QStringLiteral("sled"), QStringLiteral("opensuse-leap"),
        QStringLiteral("opensuse-tumbleweed"), QStringLiteral("opensuse"),
    };
    static const QSet<QString> archFamily = {
        QStringLiteral("arch"), QStringLiteral("manjaro"), QStringLiteral("endeavouros"),
        QStringLiteral("garuda"),
    };

    if (debianFamily.contains(id))
        return QStringLiteral("debian");
    if (rhelFamily.contains(id))
        return QStringLiteral("rhel");
    if (suseFamily.contains(id))
        return QStringLiteral("suse");
    if (archFamily.contains(id))
        return QStringLiteral("arch");
    if (id == QLatin1String("alpine"))
        return QStringLiteral("alpine");
    return QStringLiteral("other");
}

QString HostFacts::displayName() const
{
    if (!prettyName.isEmpty())
        return prettyName;
    if (!osName.isEmpty())
        return version.isEmpty() ? osName : QStringLiteral("%1 %2").arg(osName, version);
    if (!sysName.isEmpty())
        return version.isEmpty() ? sysName : QStringLiteral("%1 %2").arg(sysName, version);
    return QString();
}

HostFacts hostFactsFromProbe(const QByteArray &output)
{
    HostFacts facts;
    // 探测脚本是自己写的，只输出 ASCII + os-release 里的展示串；按 UTF-8 解
    // 即可。逐行 split 而不是用正则：一行一个值，格式在脚本里写死了。
    const QString text = QString::fromUtf8(output);
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq);
        if (!key.startsWith(QLatin1String("TT_")))
            continue;
        const QString value = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("TT_OS_ID"))
            facts.osId = value;
        else if (key == QLatin1String("TT_OS_NAME"))
            facts.osName = value;
        else if (key == QLatin1String("TT_OS_PRETTY"))
            facts.prettyName = value;
        else if (key == QLatin1String("TT_OS_VERSION"))
            facts.version = value;
        else if (key == QLatin1String("TT_OS_CODENAME"))
            facts.codename = value;
        else if (key == QLatin1String("TT_SYS"))
            facts.sysName = value;
        else if (key == QLatin1String("TT_KERNEL"))
            facts.kernel = value;
        else if (key == QLatin1String("TT_ARCH"))
            facts.arch = value;
        else if (key == QLatin1String("TT_INIT"))
            facts.init = value;
        else if (key == QLatin1String("TT_PKG"))
            facts.packageManager = value;
        else if (key == QLatin1String("TT_SUDO"))
            facts.hasSudo = (value == QLatin1String("1"));
        else if (key == QLatin1String("TT_CONTAINER"))
            facts.isContainer = (value == QLatin1String("1"));
    }
    facts.family = hostFamilyForOsId(facts.osId);
    facts.detectedAt = QDateTime::currentSecsSinceEpoch();
    return facts;
}
