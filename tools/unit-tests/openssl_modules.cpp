// OpenSSL legacy provider 的自带模块目录探测（RDP NLA 需要 MD4）。
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "app/opensslmodules.h"

namespace
{
int failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++failures;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    const QString appDir = dir.filePath(QStringLiteral("app/bin"));
    QDir().mkpath(appDir);
    check(opensslmodules::findProviderDirectory(appDir).isEmpty(), QStringLiteral("没有模块目录时返回空"));

#ifdef Q_OS_LINUX
    const QString moduleDir = dir.filePath(QStringLiteral("app/lib/ossl-modules"));
    QDir().mkpath(moduleDir);
    QFile provider(moduleDir + QStringLiteral("/legacy.so"));
    check(provider.open(QIODevice::WriteOnly), QStringLiteral("构造 legacy.so"));
    provider.write("x");
    provider.close();
    check(opensslmodules::findProviderDirectory(appDir) == QDir::cleanPath(moduleDir),
          QStringLiteral("Linux 找到 ../lib/ossl-modules"));
#endif

    std::printf("\n%s（失败 %d 项）\n", failures == 0 ? "全部通过" : "有失败", failures);
    return failures == 0 ? 0 : 1;
}
