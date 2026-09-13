#include "app/autostart.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>

namespace
{

// Exec= 行里可执行文件之后那一段(带前导空格)。应用菜单条目
// (assets/tatoterm.desktop)故意不带它，只有自启动条目带——见
// autostart::kTrayFlag 的注释。
QString execArguments()
{
    return QLatin1Char(' ') + QString::fromLatin1(autostart::kTrayFlag);
}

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

} // namespace

namespace autostart
{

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

bool setEnabled(bool enabled)
{
    return enabled ? writeFile() : removeFile();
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

} // namespace autostart
