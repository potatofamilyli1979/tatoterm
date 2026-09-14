#include "terminal/terminalfontsettings.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QSettings>

// 系统"等宽"字体别名在某些发行版上会解析到类似 Noto Sans Mono CJK 这种
// 中日韩合并字体——这类字体虽然名字里带 Mono，但 QFontInfo::fixedPitch()
// 实测为 false，且 averageCharWidth()(约等于全角 CJK 字符宽度)跟西文字符
// 实际 advance(半角宽度)对不上，按前者算终端格子宽度、按字体实际 metrics 画
// 字符，两者不一致就会出现西文字符错位重叠。实测过：DejaVu Sans Mono/
// Liberation Mono/Noto Mono 这类纯等宽字体 fixedPitch()==true 且 avgW==每个
// 字符的 advance，渲染正常。所以这里在拿到系统默认等宽字体后先验一遍
// fixedPitch()，不是真正等宽就换一个已知没问题的等宽字体顶上，而不是无条件
// 信任"系统默认"这个别名。
QFont resolveTerminalMonoFont(int pointSize)
{
    QFont systemFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    systemFont.setPointSize(pointSize);
    if (QFontInfo(systemFont).fixedPitch())
        return systemFont;

    static const QStringList kFallbacks = {
        QStringLiteral("DejaVu Sans Mono"),
        QStringLiteral("Liberation Mono"),
        QStringLiteral("Noto Mono"),
        QStringLiteral("Consolas"),
        QStringLiteral("Menlo"),
    };
    for (const QString &family : kFallbacks) {
        QFont candidate(family, pointSize);
        if (QFontInfo(candidate).fixedPitch())
            return candidate;
    }
    return systemFont;
}

// 字体：terminal/fontFamily 为空(默认，从没在设置页显式选过) 时完全维持
// resolveTerminalMonoFont() 那套"系统等宽字体 + fixedPitch 校验回退"逻辑，
// 不因为加了这个设置项就退化；只有用户在设置页显式选了一个字体族，才用
// 那个字体族直接构造 QFont(不走 fixedPitch 校验——用户自己选的，信任这个
// 选择)。terminal/fontSize 独立于是否显式选字体族都生效，默认 11 跟以前
// 硬编码的字号一致。
QFont settingsTerminalFont()
{
    QSettings settings;
    const int pointSize = settings.value(QStringLiteral("terminal/fontSize"), 11).toInt();
    const QString family = settings.value(QStringLiteral("terminal/fontFamily")).toString();
    QFont font = family.isEmpty() ? resolveTerminalMonoFont(pointSize) : QFont(family, pointSize);
    // hinting 显式跟应用字体保持一致。TermWidget 用 QFontMetrics(F) 直接量这个
    // 字体来定格宽(m_cellWidth)和字距校准，而 QFontMetrics **不会**从 widget/应用
    // 字体继承没设置的属性；真正画的时候 QPainter::setFont() 却会拿 widget 的字体
    // 补全。不显式设的话，Windows 上(main.cpp 把应用字体设成了 PreferNoHinting)
    // 就会变成"按全 hinting 量、按无 hinting 画"，终端字符在长 run 里错位。
    // Linux 上应用字体是默认档，这里复制过来还是默认档，行为不变。
    font.setHintingPreference(QGuiApplication::font().hintingPreference());
    return font;
}
