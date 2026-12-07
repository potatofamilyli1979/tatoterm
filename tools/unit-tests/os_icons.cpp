// 国产发行版 os-release ID → 图标资源映射（P2 小优化）。
#include <QApplication>
#include <QColor>
#include <cstdio>

#include "style/osicons.h"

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
    QApplication app(argc, argv);
    const struct
    {
        const char *id;
        const char *file;
    } cases[] = {
        {"kylin", "kylin.svg"},       {"neokylin", "kylin.svg"},   {"uos", "uos.svg"},
        {"uniontech", "uos.svg"},     {"openeuler", "openeuler.svg"},
        {"anolis", "anolis.svg"},     {"openanolis", "anolis.svg"},
        {"opencloudos", "opencloudos.svg"},
    };
    for (const auto &item : cases) {
        const QString path = osicons::resourceForOsId(QString::fromLatin1(item.id));
        check(path.endsWith(QString::fromLatin1(item.file)), QStringLiteral("映射 %1").arg(QString::fromLatin1(item.id)),
              path);
        check(!osicons::forOsId(QString::fromLatin1(item.id), QColor(80, 80, 80), 16).isNull(),
              QStringLiteral("图标可渲染 %1").arg(QString::fromLatin1(item.id)));
    }
    check(osicons::resourceForOsId(QStringLiteral("unknown-distro")).endsWith(QStringLiteral("linux.svg")),
          QStringLiteral("未知发行版退回 Tux"));
    check(osicons::resourceForOsId(QStringLiteral("ubuntu")).endsWith(QStringLiteral("ubuntu.svg")),
          QStringLiteral("原有映射不回归"));

    std::printf("\n%s（失败 %d 项）\n", failures == 0 ? "全部通过" : "有失败", failures);
    return failures == 0 ? 0 : 1;
}
