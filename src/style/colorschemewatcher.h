#pragma once

#include <QObject>

#ifdef TATOTERM_HAVE_DBUS
#include <QDBusVariant>
#endif

// 系统深浅色偏好。
//
// **公开接口(isDark() + darkChanged)两个平台完全一致**，底下换实现——
// style/theme.cpp 有十几处用到它，不该感知平台差别。
//
// Linux：直接查 xdg-desktop-portal 的 Settings 接口，不用
// QStyleHints::colorScheme()。原因(实测踩过)：GNOME 下常见的
// QT_QPA_PLATFORMTHEME=qt6ct(用 qt6ct 统一管 Qt 应用外观)会让 Qt 内置的
// 深浅色检测(内部也是走 portal，但代码路径挂在 Qt 自己的
// QGenericUnixTheme 上)被 qt6ct 的 QPlatformTheme 插件整个接管掉，
// colorScheme() 从此只会返回 Unknown，哪怕 gsettings 里
// org.gnome.desktop.interface color-scheme 明明已经是 prefer-dark。
// 直接跟 portal 对话是 freedesktop 标准做法，跟装了哪个 Qt 平台主题
// 插件无关；portal 不可达时(比如精简环境没装 xdg-desktop-portal)才退回
// QStyleHints 兜底。
//
// Windows：**就用 QStyleHints::colorScheme()**。上面那个规避的是 Linux 特有
// 的平台主题插件问题，Windows 上不存在——Qt 直接读注册表的
// AppsUseLightTheme，没有中间插件能把它接管掉。所以这边用的就是 Linux 那条
// 兜底路径本身，不是"降级方案"。
class ColorSchemeWatcher : public QObject
{
    Q_OBJECT

public:
    explicit ColorSchemeWatcher(QObject *parent = nullptr);

    bool isDark() const { return m_dark; }

signals:
    void darkChanged(bool dark);

#ifdef TATOTERM_HAVE_DBUS
private slots:
    void handleSettingChanged(QString settingNamespace, QString key, QDBusVariant value);
#endif

private:
    // portal 那条路和 QStyleHints 那条路都要用，提出来不重复写两遍。
    void followQtStyleHints();

    bool m_dark = false;
};
