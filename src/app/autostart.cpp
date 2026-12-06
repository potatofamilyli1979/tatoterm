#include "app/autostart.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#ifdef Q_OS_WIN
#include <QCoreApplication>
#include <QSettings>
#else
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#endif
#ifdef Q_OS_MACOS
#include <QCoreApplication>
#include <QDir>
#endif

namespace
{

// Exec= 行(Linux) / Run 值(Windows)里可执行文件之后那一段(带前导空格)。应用
// 菜单条目(assets/tatoterm.desktop)故意不带它，只有自启动条目带——见
// autostart::kTrayFlag 的注释。
QString execArguments()
{
    return QLatin1Char(' ') + QString::fromLatin1(autostart::kTrayFlag);
}

#ifdef Q_OS_WIN
// Windows：HKCU\Software\Microsoft\Windows\CurrentVersion\Run 下的一个字符串值，
// 登录时由 Explorer 按值里的命令行启动。每用户、不需要管理员权限，是 Windows 上
// "开机自启动"最常规的做法——任务管理器的"启动应用"页会列出来，用户也能在那里
// 关掉(关掉只是在另一个键里记一笔"已禁用"，这个值本身还在，所以设置页的开关
// 那种情况下仍会显示为开着；这是系统层面的开关，不去读它)。
constexpr const char *kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const char *kRunValue = "TatoTerm";

QString runValueName()
{
    return QString::fromLatin1(kRunValue);
}

// 路径带引号：exe 很可能装在 "C:\Program Files\..." 下，不加引号 Explorer 会按
// 空格把命令行切开。用当前进程的绝对路径——Windows 上没有 PATH 里的 "tatoterm"
// 这种约定，Linux 那边 Exec=tatoterm 靠的是 /usr/bin。
QString runCommand()
{
    return QLatin1Char('"') + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + QLatin1Char('"') +
        execArguments();
}
#else
QString fileContents()
{
    return QStringLiteral("[Desktop Entry]\n"
                          "Type=Application\n"
                          "Version=1.0\n"
                          "Name=TatoTerm\n"
                          "Comment=终端与远程桌面客户端\n"
                          "Exec=tatoterm%1\n"
                          "Icon=tatoterm\n"
                          "Terminal=false\n"
                          "Categories=Utility;TerminalEmulator;RemoteAccess;\n"
                          "StartupWMClass=tatoterm\n"
                          "X-GNOME-Autostart-enabled=true\n")
        .arg(execArguments());
}

// 整个文件原样写回(逐行改完再拼起来，或直接写一份全新的)。用 QSaveFile
// 而不是 QFile：这个目录下的文件是桌面环境下次登录要读的，写到一半被中断
// 会留下一个半截条目(表现为"自启动莫名其妙失效")，QSaveFile 是先写临时
// 文件再原子替换。
bool saveLines(const QStringList &lines)
{
    const QString path = autostart::filePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);
    out << lines.join(QLatin1Char('\n'));
    out.flush();
    return file.commit();
}
#endif

} // namespace

namespace autostart
{

#ifdef Q_OS_WIN
QString filePath()
{
    return QString::fromLatin1(kRunKey) + QLatin1Char('\\') + runValueName();
}

bool exists()
{
    return QSettings(QString::fromLatin1(kRunKey), QSettings::NativeFormat).contains(runValueName());
}

bool writeFile()
{
    QSettings run(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
    run.setValue(runValueName(), runCommand());
    run.sync();
    return run.status() == QSettings::NoError && exists();
}

bool removeFile()
{
    QSettings run(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
    run.remove(runValueName());
    run.sync();
    return run.status() == QSettings::NoError && !exists();
}

bool upgradeLegacyEntry()
{
    // 跟 Linux 版同一个原则：只补 --tray，不改路径。值里的路径可能是用户自己改的，
    // 也可能指向另一份安装——开发构建从别的目录跑起来时，不能顺手把自启动改指
    // 到自己身上。
    QSettings run(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
    if (!run.contains(runValueName()))
        return false;
    const QString command = run.value(runValueName()).toString();
    if (command.isEmpty() || command.contains(QString::fromLatin1(kTrayFlag)))
        return false;
    run.setValue(runValueName(), command + execArguments());
    run.sync();
    return run.status() == QSettings::NoError;
}
#elif defined(Q_OS_MACOS)
// macOS：~/Library/LaunchAgents/com.tatoterm.app.plist，登录时由 launchd
// 以 --tray 启动。不是 .desktop（macOS 不认），也不写全局 LaunchDaemon。
QString filePath()
{
    return QDir::homePath() + QStringLiteral("/Library/LaunchAgents/com.tatoterm.app.plist");
}

bool exists()
{
    return QFile::exists(filePath());
}

bool writeFile()
{
    const QString path = filePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);
    out << autostart::macLaunchAgentContents(QCoreApplication::applicationFilePath());
    out.flush();
    return file.commit();
}

bool removeFile()
{
    QFile file(filePath());
    return !file.exists() || file.remove();
}

bool upgradeLegacyEntry()
{
    // macOS 之前没有写过自启动条目，不存在需要原地升级的旧格式。
    return false;
}
#else
QString filePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
        QStringLiteral("/autostart/tatoterm.desktop");
}

bool exists()
{
    return QFile::exists(filePath());
}

bool writeFile()
{
    // fileContents() 结尾本来就带换行，split/join 一圈只是为了跟
    // upgradeLegacyEntry() 共用同一个落盘函数，会多出一个无害的空尾巴元素。
    return saveLines(fileContents().split(QLatin1Char('\n')));
}

bool removeFile()
{
    QFile file(filePath());
    return !file.exists() || file.remove();
}

bool upgradeLegacyEntry()
{
    QFile file(filePath());
    if (!file.exists())
        return false;
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    file.close();

    bool changed = false;
    for (QString &line : lines) {
        // 只认行首的 "Exec="。.desktop 规范里键名大小写不敏感，但这里要处理
        // 的是"自己上一版写出来的那种条目"，不是通用的 .desktop 解析器——
        // 认不住的情况一律不动它，宁可这个条目继续按老样子弹窗口，也不要
        // 去改写一个我们没看懂的文件。
        if (!line.startsWith(QStringLiteral("Exec=")))
            continue;
        if (line.contains(QString::fromLatin1(kTrayFlag)))
            return false; // 已经是带参数的新格式，不动文件(避免每次启动都写盘)
        // 参数追加在原有内容后面，不整行替换成 "Exec=tatoterm --tray"——
        // 用户可能把这里改成了绝对路径，那样改会把他的改动冲掉。
        line += execArguments();
        changed = true;
    }
    if (!changed)
        return false;

    return saveLines(lines);
}
#endif

QString macLaunchAgentContents(const QString &programPath)
{
    QString escaped = programPath;
    escaped.replace(QLatin1Char('&'), QLatin1String("&amp;"));
    escaped.replace(QLatin1Char('<'), QLatin1String("&lt;"));
    escaped.replace(QLatin1Char('>'), QLatin1String("&gt;"));
    escaped.replace(QLatin1Char('"'), QLatin1String("&quot;"));
    escaped.replace(QLatin1Char('\''), QLatin1String("&apos;"));
    return QStringLiteral(
               "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
               "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
               "<plist version=\"1.0\">\n"
               "<dict>\n"
               "  <key>Label</key><string>com.tatoterm.app</string>\n"
               "  <key>ProgramArguments</key>\n"
               "  <array>\n"
               "    <string>%1</string>\n"
               "    <string>%2</string>\n"
               "  </array>\n"
               "  <key>RunAtLoad</key><true/>\n"
               "  <key>KeepAlive</key><false/>\n"
               "</dict>\n"
               "</plist>\n")
        .arg(escaped, QString::fromLatin1(kTrayFlag));
}

bool setEnabled(bool enabled)
{
    return enabled ? writeFile() : removeFile();
}

} // namespace autostart
