// 无障碍（P2-4）：高对比度主题的对比度 + 关键控件的屏幕阅读器标签。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/accessibility.cpp /tmp/accessibility
//   QT_QPA_PLATFORM=offscreen /tmp/accessibility
#include <QAccessible>
#include <QApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <cstdio>
#include <cmath>

#include "app/sessionstatusbar.h"
#include "style/theme.h"
#include "terminal/experimental/termwidget.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

double channel(double value)
{
    value /= 255.0;
    return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

double luminance(const QColor &color)
{
    return 0.2126 * channel(color.red()) + 0.7152 * channel(color.green()) + 0.0722 * channel(color.blue());
}

double contrast(const QColor &a, const QColor &b)
{
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
} // namespace

int main(int argc, char **argv)
{
    QTemporaryDir configDir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, configDir.path());
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTermTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermTest"));

    theme::setColorSchemeOverride(QStringLiteral("high-contrast"));
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);
    check(theme::highContrast(), QStringLiteral("high-contrast 生效"));
    check(theme::bg() == QColor(0, 0, 0) && theme::text() == QColor(255, 255, 255),
          QStringLiteral("黑底白字"));
    check(theme::accent() == QColor(0xff, 0xd4, 0x00), QStringLiteral("黄色强调色"));
    check(contrast(theme::bg(), theme::text()) >= 7.0, QStringLiteral("正文对比度 ≥ 7:1"),
          QString::number(contrast(theme::bg(), theme::text())));
    check(contrast(theme::bg(), theme::accent()) >= 4.5, QStringLiteral("强调色对比度 ≥ 4.5:1"),
          QString::number(contrast(theme::bg(), theme::accent())));
    check(contrast(theme::bg(), theme::dividerColor()) >= 3.0, QStringLiteral("分隔线可见"),
          QString::number(contrast(theme::bg(), theme::dividerColor())));
    check(app.styleSheet().contains(QStringLiteral("#ffd400")),
          QStringLiteral("高对比度 QSS 已加载"));

    // 关键控件要有屏幕阅读器可读的名字。
    SessionStatusBar bar;
    bar.setAssistantToggle(true, false);
    bar.setTunnelButton(true, 2);
    bar.setRecordingButton(true, true);
    bar.setMonitorText(QStringLiteral("CPU 1%"));
    check(!bar.accessibleName().isEmpty(), QStringLiteral("状态栏有 accessibleName"),
          bar.accessibleName());
    QStringList buttonNames;
    for (QToolButton *button : bar.findChildren<QToolButton *>()) {
        if (button->isVisibleTo(&bar) && button->accessibleName().isEmpty())
            buttonNames.append(button->text());
    }
    check(buttonNames.isEmpty(), QStringLiteral("可见工具按钮都有 accessibleName"),
          buttonNames.join(QStringLiteral(", ")));
    check(bar.findChildren<QToolButton *>().size() >= 3, QStringLiteral("状态栏按钮已创建"));
    check(QAccessible::queryAccessibleInterface(&bar) != nullptr, QStringLiteral("状态栏可被辅助技术访问"));

    const auto findButton = [&bar](const QString &name) -> QToolButton * {
        for (QToolButton *button : bar.findChildren<QToolButton *>()) {
            if (button->accessibleName() == name)
                return button;
        }
        return nullptr;
    };
    bar.setSessionActionsEnabled(false);
    bool disabled = true;
    for (const QString &name : {QStringLiteral("侧面板"), QStringLiteral("AI 助手"),
                                QStringLiteral("端口转发"), QStringLiteral("会话录制")}) {
        QToolButton *button = findButton(name);
        disabled = disabled && button != nullptr && !button->isEnabled();
    }
    check(disabled, QStringLiteral("连接未就绪时左侧动作按钮全部禁用"));
    bar.setSessionActionsEnabled(true);
    bool enabled = true;
    for (const QString &name : {QStringLiteral("侧面板"), QStringLiteral("AI 助手"),
                                QStringLiteral("端口转发"), QStringLiteral("会话录制")}) {
        QToolButton *button = findButton(name);
        enabled = enabled && button != nullptr && button->isEnabled();
    }
    check(enabled, QStringLiteral("连接恢复后左侧动作按钮恢复"));

    // 全屏时状态栏必须保持隐藏：RDP 自动重连会让状态变化继续调用
    // setSessionInfo()，不能让它把状态栏重新 show() 出来。
    bar.setSessionInfo(QStringLiteral("rdp"), QStringLiteral("host"), ConnectionState::Connected);
    check(bar.isVisible(), QStringLiteral("非全屏时状态更新会显示状态栏"));
    bar.setFullscreen(true);
    bar.setSessionInfo(QStringLiteral("rdp"), QStringLiteral("host"), ConnectionState::Connecting);
    check(!bar.isVisible(), QStringLiteral("全屏时状态更新不会重新显示状态栏"));
    bar.setFullscreen(false);
    bar.setSessionInfo(QStringLiteral("rdp"), QStringLiteral("host"), ConnectionState::Connected);
    check(bar.isVisible(), QStringLiteral("退出全屏后状态栏可恢复显示"));

    TermWidget term;
    check(!term.accessibleName().isEmpty() && term.accessibleName().contains(QStringLiteral("终端")),
          QStringLiteral("终端有 accessibleName"), term.accessibleName());
    check(QAccessible::queryAccessibleInterface(&term) != nullptr, QStringLiteral("终端可被辅助技术访问"));

    theme::setColorSchemeOverride(QStringLiteral("system"));
    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
