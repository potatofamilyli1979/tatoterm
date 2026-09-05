#pragma once

#include <QDBusVariant>
#include <QObject>

// 系统深浅色偏好——直接查 xdg-desktop-portal 的 Settings 接口，不用
// QStyleHints::colorScheme()。原因(实测踩过)：GNOME 下常见的
// QT_QPA_PLATFORMTHEME=qt6ct(用 qt6ct 统一管 Qt 应用外观)会让 Qt 内置的
// 深浅色检测(内部也是走 portal，但代码路径挂在 Qt 自己的
// QGenericUnixTheme 上)被 qt6ct 的 QPlatformTheme 插件整个接管掉，
// colorScheme() 从此只会返回 Unknown，哪怕 gsettings 里
// org.gnome.desktop.interface color-scheme 明明已经是 prefer-dark。
// 直接跟 portal 对话是 freedesktop 标准做法，跟装了哪个 Qt 平台主题
// 插件无关；portal 不可达时(比如精简环境没装 xdg-desktop-portal)才退回
// QStyleHints 兜底。
class ColorSchemeWatcher : public QObject
{
    Q_OBJECT

public:
    explicit ColorSchemeWatcher(QObject *parent = nullptr);

    bool isDark() const { return m_dark; }

signals:
    void darkChanged(bool dark);

private slots:
    void handleSettingChanged(QString settingNamespace, QString key, QDBusVariant value);

private:
    bool m_dark = false;
};
