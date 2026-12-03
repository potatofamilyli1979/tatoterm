#include "core/translator.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QProcess>
#include <QRegularExpression>
#include <QFile>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QTranslator>

namespace
{
// 跟设置页"通用 · 界面语言"读写的是同一个 key。**用 "app/" 前缀，不要用
// "general/"**：settingsgeneralpage.cpp 顶部记着这个坑——QSettings 的
// IniFormat 对字面量恰好是 "general" 的顶层组名有历史遗留的特殊处理，写盘会
// 变成 "[%General]"，重新从磁盘解析出来之后组名是 "General"，再用代码里原样
// 写的小写 "general/xxx" 去查就查不到了（同一个对象"刚写完立刻读"才会命中），
// 表现成"这个设置每次重启都像没保存过"。
constexpr const char *kSettingsKey = "app/language";
constexpr const char *kSystemCode = "system";
constexpr const char *kSimplified = "zh_CN";
constexpr const char *kTraditional = "zh_TW";
constexpr const char *kEnglish = "en";

// 系统区域 → 我们支持的语言。zh 系按地区分简繁（TW/HK/MO 算繁体，其余算简体），
// 其它语言一律落 en——我们只有这三种，日语法语之类选"跟随系统"就是英文界面，
// 比给一屏看不懂的中文强。
QString normalizeLanguage(const QString &name)
{
    if (name.isEmpty())
        return QString();
    if (name.startsWith(QLatin1String("zh"), Qt::CaseInsensitive)) {
        if (name.contains(QLatin1String("Hant"), Qt::CaseInsensitive)
            || name.contains(QLatin1String("TW"), Qt::CaseInsensitive)
            || name.contains(QLatin1String("HK"), Qt::CaseInsensitive)
            || name.contains(QLatin1String("MO"), Qt::CaseInsensitive))
            return QString::fromLatin1(kTraditional);
        return QString::fromLatin1(kSimplified);
    }
    if (name.startsWith(QLatin1String("en"), Qt::CaseInsensitive))
        return QString::fromLatin1(kEnglish);
    return QString();
}

QString resolveSystemLanguage()
{
    // **按顺序取第一个能识别的语言**，不能“扫到中文就用中文”：一个把英文排在
    // 首选的用户，uiLanguages() 里也可能带着 zh-Hans 作为后备，扫到就用会违背
    // 他的选择。
    //
    // 优先 uiLanguages()：macOS 上应用包的本地化声明会影响 QLocale::system()，
    // 但 uiLanguages() 反映的是用户的偏好语言列表；配合 Info.plist 里的
    // CFBundleLocalizations，中文系统能稳定拿到中文。
    const QLocale system = QLocale::system();
    QStringList names = system.uiLanguages();
    names << system.name();
    for (const QString &name : names) {
        const QString code = normalizeLanguage(name);
        if (!code.isEmpty())
            return code;
    }

#ifdef Q_OS_MACOS
    // 极端情况下 Qt 报上来的两个来源都被压成英文（比如应用未声明本地化、
    // 或者从 Finder 启动时 locale 环境缺失）。直接问系统偏好设置里的
    // AppleLanguages，取第一项——它才是用户在“语言与地区”里排的顺序。
    QProcess process;
    process.start(QStringLiteral("defaults"),
                  {QStringLiteral("read"), QStringLiteral("-g"), QStringLiteral("AppleLanguages")});
    if (process.waitForFinished(500)) {
        const QString output = QString::fromUtf8(process.readAllStandardOutput());
        static const QRegularExpression firstLanguage(QStringLiteral("\"([A-Za-z-]+)\""));
        const auto match = firstLanguage.match(output);
        if (match.hasMatch()) {
            const QString code = normalizeLanguage(match.captured(1));
            if (!code.isEmpty())
                return code;
        }
    }
#endif

    return QString::fromLatin1(kEnglish);
}

QString appTranslationPath(const QString &code)
{
    return QStringLiteral(":/i18n/tatoterm_%1.qm").arg(code);
}
} // namespace

QVector<translator::Language> translator::availableLanguages()
{
    return {
        // 这一项跟着**当前界面语言**走，所以走 translate()（另外三项是各自语言的
        // 自称，永远不翻译）。translator 是命名空间、没有 tr()，得写显式上下文。
        {QString::fromLatin1(kSystemCode), QCoreApplication::translate("translator", "跟随系统")},
        {QString::fromLatin1(kSimplified), QStringLiteral("简体中文")},
        {QString::fromLatin1(kTraditional), QStringLiteral("繁體中文")},
        {QString::fromLatin1(kEnglish), QStringLiteral("English")},
    };
}

QString translator::languageCode()
{
    const QString stored = QSettings().value(QString::fromLatin1(kSettingsKey)).toString().trimmed();
    for (const Language &language : availableLanguages()) {
        if (language.code == stored)
            return stored;
    }
    return QString::fromLatin1(kSystemCode); // 没设过 / 值不认识 → 跟随系统
}

void translator::setLanguageCode(const QString &code)
{
    QSettings().setValue(QString::fromLatin1(kSettingsKey), code);
}

QString translator::resolvedLanguageCode()
{
    const QString code = languageCode();
    return code == QLatin1String(kSystemCode) ? resolveSystemLanguage() : code;
}

void translator::install(QApplication &app)
{
    const QString code = resolvedLanguageCode();

    // 1) 我们自己的翻译。zh_CN 没有也不需要有文件——源码里的字符串就是简体
    //    中文，什么都不装正好是它。另外两种语言缺文件就是构建漏了，明确报出来。
    const QString path = appTranslationPath(code);
    if (QFile::exists(path)) {
        auto *xmlTranslator = new QTranslator(&app);
        if (xmlTranslator->load(path))
            app.installTranslator(xmlTranslator);
        else
            qWarning() << "[translator] 翻译文件装载失败:" << path;
    } else if (code != QLatin1String(kSimplified)) {
        qWarning() << "[translator] 没有这个语言的翻译文件(构建里少了 .qm?):" << path;
    }

    // 2) Qt 自带控件的翻译（标准对话框按钮"是/否"、QFileDialog 内部文字……）。
    //    Linux 上来自系统 Qt 的 translations 目录，文件是 qtbase_<code>.qm。
    //    Windows 上两处都不一样：QLibraryInfo 算出来的是 Qt 安装前缀(随包分发时
    //    exe 旁边根本没有这个目录)，windeployqt 部署的是 exe 旁 translations/ 下
    //    合并好的 qt_<code>.qm(qt_ 在 Qt 安装目录里只是个 99 字节的目录文件，
    //    部署出来的才是真内容)。所以按"exe 旁边优先、Qt 前缀其次"、"qtbase_ 优先、
    //    qt_ 其次"找第一个能装上的。以前只认 Qt 前缀下的 qtbase_，Windows 上
    //    一个都找不到，确认框的按钮一直是英文 Yes/No。
    const QStringList qtDirs = {QCoreApplication::applicationDirPath() + QStringLiteral("/translations"),
                                QLibraryInfo::path(QLibraryInfo::TranslationsPath)};
    const QStringList qtNames = {QStringLiteral("qtbase_%1.qm").arg(code), QStringLiteral("qt_%1.qm").arg(code)};
    bool qtLoaded = false;
    for (const QString &dir : qtDirs) {
        for (const QString &name : qtNames) {
            const QString qtPath = dir + QLatin1Char('/') + name;
            if (!QFile::exists(qtPath))
                continue;
            auto *qtTranslator = new QTranslator(&app);
            if (qtTranslator->load(qtPath)) {
                app.installTranslator(qtTranslator);
                qInfo() << "[translator] Qt 自带翻译:" << qtPath;
                qtLoaded = true;
                break;
            }
            delete qtTranslator;
        }
        if (qtLoaded)
            break;
    }
    if (!qtLoaded && code != QLatin1String(kEnglish))
        qWarning() << "[translator] 没找到 Qt 自带控件的翻译，标准对话框按钮会是英文:" << qtDirs;

    // 3) 区域设置跟着语言走：QLocale() 用到的日期/数字/文件大小格式（比如
    //    upgradedialog 里的 formattedDataSize）才不会跟界面语言打架。
    QLocale::setDefault(QLocale(code));

    qInfo() << "[translator] 界面语言:" << code << (code == QString::fromLatin1(kSimplified)
                                                        ? QStringLiteral("(源码即中文，无需翻译文件)")
                                                        : path);
}
