#include "app/opensslmodules.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace opensslmodules
{
namespace
{
bool hasLegacyProvider(const QString &dir)
{
    const QDir directory(dir);
    if (!directory.exists())
        return false;
    for (const QFileInfo &entry : directory.entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        if (entry.fileName().startsWith(QStringLiteral("legacy.")))
            return true;
    }
    return false;
}

QStringList candidateDirectories(const QString &appDir)
{
    const QDir base(appDir);
#ifdef Q_OS_WIN
    return {base.filePath(QStringLiteral("ossl-modules"))};
#elif defined(Q_OS_MACOS)
    // applicationDirPath() 是 TatoTerm.app/Contents/MacOS
    return {base.filePath(QStringLiteral("../Resources/ossl-modules")),
            base.filePath(QStringLiteral("ossl-modules"))};
#else
    // AppImage 里是 usr/bin；普通安装是 /usr/bin，找不到时不影响系统默认路径。
    return {base.filePath(QStringLiteral("../lib/ossl-modules")),
            base.filePath(QStringLiteral("ossl-modules"))};
#endif
}
} // namespace

QString findProviderDirectory(const QString &appDir)
{
    for (const QString &dir : candidateDirectories(appDir)) {
        if (hasLegacyProvider(dir))
            return QDir::cleanPath(dir);
    }
    return {};
}

void configure()
{
    if (qEnvironmentVariableIsSet("OPENSSL_MODULES"))
        return;
    const QString dir = findProviderDirectory(QCoreApplication::applicationDirPath());
    if (!dir.isEmpty())
        qputenv("OPENSSL_MODULES", dir.toUtf8());
}
} // namespace opensslmodules
