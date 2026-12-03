#include "style/osicons.h"

#include <QHash>
#include <QPainter>
#include <QPixmap>

namespace
{
const QString kGenericIcon = QStringLiteral(":/icons/os/linux.svg");

// os-release 的 ID 和 simple-icons 的文件名不是一一对应的（rocky → rockylinux、
// alpine → alpinelinux）。没列出来的（openEuler/麒麟/统信/Anolis 这些中文场景
// 常见的发行版）统一退回通用 Linux 图标——总比不显示好，名字在详情面板里
// 和 tooltip 里都有。
//
// 注意 windows/darwin 这类非 Linux 目标：探测脚本是 sh 写的，Windows 上根本
// 跑不通，不会产生 facts，所以这里不用考虑。
QString slugForOsId(const QString &osId)
{
    static const QHash<QString, QString> slugs = {
        {QStringLiteral("ubuntu"), QStringLiteral("ubuntu")},
        {QStringLiteral("debian"), QStringLiteral("debian")},
        {QStringLiteral("raspbian"), QStringLiteral("debian")},
        {QStringLiteral("linuxmint"), QStringLiteral("linuxmint")},
        {QStringLiteral("kali"), QStringLiteral("kalilinux")},
        {QStringLiteral("deepin"), QStringLiteral("deepin")},
        {QStringLiteral("rhel"), QStringLiteral("redhat")},
        {QStringLiteral("redhat"), QStringLiteral("redhat")},
        {QStringLiteral("centos"), QStringLiteral("centos")},
        {QStringLiteral("rocky"), QStringLiteral("rockylinux")},
        {QStringLiteral("almalinux"), QStringLiteral("almalinux")},
        {QStringLiteral("fedora"), QStringLiteral("fedora")},
        {QStringLiteral("alinux"), QStringLiteral("alibabacloud")},
        {QStringLiteral("alios"), QStringLiteral("alibabacloud")},
        {QStringLiteral("sles"), QStringLiteral("suse")},
        {QStringLiteral("sled"), QStringLiteral("suse")},
        {QStringLiteral("opensuse"), QStringLiteral("opensuse")},
        {QStringLiteral("opensuse-leap"), QStringLiteral("opensuse")},
        {QStringLiteral("opensuse-tumbleweed"), QStringLiteral("opensuse")},
        {QStringLiteral("arch"), QStringLiteral("archlinux")},
        {QStringLiteral("manjaro"), QStringLiteral("manjaro")},
        {QStringLiteral("alpine"), QStringLiteral("alpinelinux")},
        {QStringLiteral("gentoo"), QStringLiteral("gentoo")},
        {QStringLiteral("nixos"), QStringLiteral("nixos")},
        {QStringLiteral("freebsd"), QStringLiteral("freebsd")},
        {QStringLiteral("darwin"), QStringLiteral("apple")},
        {QStringLiteral("macos"), QStringLiteral("apple")},
        {QStringLiteral("linux"), QStringLiteral("linux")},
    };
    return slugs.value(osId.trimmed().toLower());
}

QString resourceForProtocolCode(const QString &protocolCode)
{
    const QString code = protocolCode.trimmed().toLower();
    if (code == QLatin1String("rdp"))
        return QStringLiteral(":/icons/protocol/rdp.svg");
    if (code == QLatin1String("vnc"))
        return QStringLiteral(":/icons/protocol/vnc.svg");
    if (code == QLatin1String("spice"))
        return QStringLiteral(":/icons/protocol/spice.svg");
    return {};
}

} // namespace

// 把一张单色 SVG 渲染成目标尺寸、把不透明像素整体换成 color。缓存键包含
// 资源路径 + 颜色（含 alpha）+ 尺寸，深浅色切换时颜色变、key 变，自然重算，
// 不需要额外的失效逻辑。
//
// 公开出来是因为右键菜单那类地方也要用同一套着色（见 hostlistview.cpp /
// grouppanel.cpp），没必要再抄一份 dpr 循环。
QIcon osicons::tintedResource(const QString &resourcePath, const QColor &color, int size)
{
    if (size <= 0 || resourcePath.isEmpty())
        return {};

    const QString key = QStringLiteral("%1|%2|%3")
                            .arg(resourcePath, color.name(QColor::HexArgb))
                            .arg(size);
    static QHash<QString, QIcon> cache;
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return *it;

    QIcon icon;
    const QIcon base(resourcePath);
    if (!base.isNull()) {
        // 和 ConnectionManagerView 的 tintedRailIcon() 同一套：SVG 先按
        // 逻辑尺寸渲染，再用 SourceIn 把不透明像素整体换成目标色。
        for (int dpr = 1; dpr <= 3; ++dpr) {
            QPixmap pixmap = base.pixmap(QSize(size, size), dpr);
            if (pixmap.isNull())
                continue;
            QPainter painter(&pixmap);
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(pixmap.rect(), color);
            icon.addPixmap(pixmap);
        }
    }
    cache.insert(key, icon);
    return icon;
}

QString osicons::resourceForOsId(const QString &osId)
{
    const QString slug = slugForOsId(osId);
    return slug.isEmpty() ? kGenericIcon : QStringLiteral(":/icons/os/%1.svg").arg(slug);
}

QIcon osicons::forOsId(const QString &osId, const QColor &color, int size)
{
    return tintedResource(resourceForOsId(osId), color, size);
}

QIcon osicons::forProtocolCode(const QString &protocolCode, const QColor &color, int size)
{
    return tintedResource(resourceForProtocolCode(protocolCode), color, size);
}
