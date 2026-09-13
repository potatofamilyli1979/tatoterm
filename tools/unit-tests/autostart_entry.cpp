// app/autostart 的隔离行为测试——只碰 XDG_CONFIG_HOME 指过去的临时目录，
// 不碰用户真实的 ~/.config/autostart。跑法见文件末尾注释。
//
// 用 tools/build_against_app.sh 编：链接的是构建目录里同一份目标代码，
// 不是另编一份 autostart.cpp（那个只是应用对象文件里的一个 .o）。
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>

#include <cstdio>

#include "app/autostart.h"

namespace
{

int g_failures = 0;

void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "[ ok ]" : "[FAIL]", what);
    if (!ok)
        ++g_failures;
}

QString readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    return QString::fromUtf8(file.readAll());
}

void writeAll(const QString &path, const QString &content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text);
    QTextStream out(&file);
    out << content;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    const QString path = autostart::filePath();
    std::printf("条目路径: %s\n", qPrintable(path));
    QFile::remove(path);

    // ① 干净状态
    check(!autostart::exists(), "初始不存在");
    check(!autostart::upgradeLegacyEntry(), "条目不存在时 upgrade 不动手");

    // ② 开启：内容里 Exec 带 --tray，且跟应用菜单条目(assets/tatoterm.desktop)
    //    只在 Exec 一行上不同
    check(autostart::setEnabled(true), "setEnabled(true) 成功");
    check(autostart::exists(), "文件已写出");
    const QString fresh = readAll(path);
    check(fresh.contains(QStringLiteral("Exec=tatoterm --tray")), "新条目 Exec 带 --tray");
    check(fresh.contains(QStringLiteral("X-GNOME-Autostart-enabled=true")), "保留 X-GNOME 键");
    check(fresh.contains(QStringLiteral("StartupWMClass=tatoterm")), "保留 StartupWMClass");
    check(!autostart::upgradeLegacyEntry(), "已是新格式时 upgrade 不写盘");

    // ③ 老版本的条目(Exec 只有 tatoterm)原地升级：只动 Exec 那一行
    writeAll(path,
             QStringLiteral("[Desktop Entry]\n"
                            "Type=Application\n"
                            "Name=TatoTerm\n"
                            "Exec=tatoterm\n"
                            "Icon=tatoterm\n"
                            "X-GNOME-Autostart-enabled=true\n"
                            "X-GNOME-Autostart-Delay=5\n"));
    check(autostart::upgradeLegacyEntry(), "老条目被升级(返回 true)");
    const QString upgraded = readAll(path);
    check(upgraded.contains(QStringLiteral("Exec=tatoterm --tray")), "升级后 Exec 带 --tray");
    check(upgraded.contains(QStringLiteral("X-GNOME-Autostart-Delay=5")),
          "用户自己加的 Delay 键没被冲掉");
    check(upgraded.contains(QStringLiteral("Name=TatoTerm\n")), "其它行原样保留");
    check(!upgraded.contains(QStringLiteral(" --tray --tray")), "不会重复追加参数");
    check(!autostart::upgradeLegacyEntry(), "升级一次之后就幂等(不再写盘)");

    // ④ 用户把 Exec 改成了绝对路径：追加参数而不是整行替换
    writeAll(path, QStringLiteral("[Desktop Entry]\nExec=/opt/tatoterm/tatoterm\n"));
    check(autostart::upgradeLegacyEntry(), "绝对路径的老条目也被升级");
    check(readAll(path).contains(QStringLiteral("Exec=/opt/tatoterm/tatoterm --tray")),
          "绝对路径被保留，只追加参数");

    // ⑤ 找不到 Exec 行：不碰这个文件(我们没看懂它)
    writeAll(path, QStringLiteral("[Desktop Entry]\nType=Application\nName=别的\n"));
    check(!autostart::upgradeLegacyEntry(), "没有 Exec 行时不改写文件");
    check(readAll(path) == QStringLiteral("[Desktop Entry]\nType=Application\nName=别的\n"),
          "没有 Exec 行时文件内容一字未动");

    // ⑥ 关闭：删掉条目
    check(autostart::setEnabled(false), "setEnabled(false) 成功");
    check(!autostart::exists(), "文件已删除");
    check(autostart::setEnabled(false), "重复关闭也算成功(本来就不存在)");

    std::printf(g_failures == 0 ? "\n全部通过\n" : "\n%d 项失败\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
