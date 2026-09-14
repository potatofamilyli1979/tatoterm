#include "style/colorschemewatcher.h"

#include <QGuiApplication>
#include <QStyleHints>

#ifdef TATOTERM_HAVE_DBUS
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#endif

#ifdef TATOTERM_HAVE_DBUS
namespace
{
constexpr auto kService = "org.freedesktop.portal.Desktop";
constexpr auto kPath = "/org/freedesktop/portal/desktop";
constexpr auto kInterface = "org.freedesktop.portal.Settings";

// portal 的 Read() 返回值(以及 SettingChanged 信号的 value 参数)是一个
// variant，里面包着 uint32：0=无偏好 1=倾向深色 2=倾向浅色，见
// freedesktop.org 的 Settings 接口规范。SettingChanged 信号那边 Qt 会先
// 解出一层到 QDBusVariant，Read() 的返回值又是另一种包法，统一转成
// QVariant 后按"能不能再解一层 QDBusVariant"分支处理，两处调用一份代码。
bool variantIsDark(const QVariant &value)
{
    QVariant inner = value;
    if (inner.canConvert<QDBusVariant>())
        inner = inner.value<QDBusVariant>().variant();
    return inner.toUInt() == 1;
}
} // namespace
#endif

// Qt 自己的深浅色检测。Linux 上是 portal 不可达时的兜底，Windows 上是唯一
// 也是正确的那条路（见头文件里的说明）。
void ColorSchemeWatcher::followQtStyleHints()
{
    m_dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this](Qt::ColorScheme scheme) {
                const bool dark = scheme == Qt::ColorScheme::Dark;
                if (dark != m_dark) {
                    m_dark = dark;
                    emit darkChanged(m_dark);
                }
            });
}

#ifdef TATOTERM_HAVE_DBUS

ColorSchemeWatcher::ColorSchemeWatcher(QObject *parent) : QObject(parent)
{
    QDBusInterface iface(QString::fromLatin1(kService), QString::fromLatin1(kPath), QString::fromLatin1(kInterface),
                          QDBusConnection::sessionBus());
    const QDBusReply<QVariant> reply =
        iface.isValid() ? iface.call(QStringLiteral("Read"), QStringLiteral("org.freedesktop.appearance"),
                                      QStringLiteral("color-scheme"))
                         : QDBusReply<QVariant>();

    if (reply.isValid()) {
        m_dark = variantIsDark(reply.value());
        QDBusConnection::sessionBus().connect(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                                               QString::fromLatin1(kInterface), QStringLiteral("SettingChanged"),
                                               this, SLOT(handleSettingChanged(QString, QString, QDBusVariant)));
    } else {
        // portal 不可达(比如精简环境没装 xdg-desktop-portal)——退回 Qt 自己
        // 的检测，好歹不是完全没有深色模式支持。
        followQtStyleHints();
    }
}

void ColorSchemeWatcher::handleSettingChanged(QString settingNamespace, QString key, QDBusVariant value)
{
    if (settingNamespace != QStringLiteral("org.freedesktop.appearance") || key != QStringLiteral("color-scheme"))
        return;
    const bool dark = variantIsDark(QVariant::fromValue(value));
    if (dark != m_dark) {
        m_dark = dark;
        emit darkChanged(m_dark);
    }
}

#else // !TATOTERM_HAVE_DBUS —— Windows

ColorSchemeWatcher::ColorSchemeWatcher(QObject *parent) : QObject(parent)
{
    followQtStyleHints();
}

#endif
