// 中文字体宽度规范化——把 Qt 给"回退字体"做的合成横向拉伸消掉。
//
// 现象(用户报告)：设置-外观里"界面字体"选 Barlow Condensed(压缩体)、"中文字体"
// 选未来荧黑(Glow Sans SC Compressed，同样是款很窄的压缩体)，重启后汉字明显
// 不是那款瘦字体，而是**被拉宽**了；如果界面字体也选成未来荧黑就正常。
//
// 原因(这台机器上逐像素量出来的，不是猜的)：
//   * Qt 渲染文字时某个字符在当前字体里没有字形，就走"回退字体"。回退字体的
//     font engine 是按**请求里的 stretch(100%)** 建的，而字体文件自己在 OS/2
//     表里声明的 usWidthClass 是 2(UltraCondensed=62.5%)，两者对不上时 Qt 会按
//     100/62.5≈1.6 倍做**合成横向拉伸**，把字形"撑"到请求的宽度上——字形轮廓
//     没换，只是 X 方向被拉宽了。
//     实测：未来荧黑单族渲染 "汉字宽" 墨迹宽 49px；放在 Barlow Condensed 后面
//     当回退族就是 77px(49×1.571)，而墨迹**高度**都是 20px 不变 => 确认是横向
//     拉伸而不是换了别的字体(扫过本机 2263 个字体族，没有任何一款能逐像素对上)。
//   * 反过来**主字体不会被这么处理**：字体数据库会把主字体实际声明的宽度采纳
//     成 stretch。所以"界面字体也选未来荧黑"时汉字是主字体渲染的、按它自己的
//     62.5% 画，不拉伸——跟用户观察到的"两个都选未来荧黑就正常"完全吻合。
//   * fontconfig 那条路走不通：给这款字体加 <edit name="width"> 规则(weak/strong
//     都试过，fc-match -v 显示 width 已经变成 100)Qt 照样拉伸：它认的是字体
//     文件里的 OS/2.usWidthClass，不是 fontconfig 的 FC_WIDTH。
//
// 做法：把用户选中的中文字体**复制一份**到应用缓存目录，只改 OS/2 表里
// usWidthClass 这一个字段(改成 5=Normal)，再用 addApplicationFont() 注册进本
// 进程。同族名的应用字体优先于系统字体，所以 QSS/headingFont() 里那个字体族
// 列表一个字都不用改，字形轮廓(真正的"瘦")也一个字节没动，只是让 Qt 不再自作
// 主张去"补宽度"。字体是用户自己装的、不能改原文件，所以走副本。
//
// 只在需要时做(字体本来就声明 Normal 就直接返回)，副本按"源文件路径+大小+修改
// 时间"缓存，同一款字体只生成一次。

#include "style/cjkfontnormalizer.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QRawFont>
#include <QSettings>
#include <QStandardPaths>

#ifdef TATOTERM_HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

namespace {

// OS/2.usWidthClass 的取值表：1=UltraCondensed(50%)、2=ExtraCondensed(62.5%)、
// 3=Condensed(75%)、4=SemiCondensed(87.5%)、5=Normal(100%)、6=SemiExpanded…、
// 9=UltraExpanded(200%)。Qt 给回退字体请求的宽度就是正常宽度，所以目标值取 5。
constexpr quint16 kWidthClassNormal = 5;

quint16 be16(const uchar *p)
{
    return quint16((quint16(p[0]) << 8) | p[1]);
}

quint32 be32(const uchar *p)
{
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
}

// 在 sfnt 表目录里找 OS/2 表的文件偏移。字体集合(ttc)和网页字体(woff/woff2)
// 的表目录结构不一样，这里不支持——返回 -1，调用方安静跳过(只是退回拉伸行为，
// 不会把字体弄坏)。
int os2TableOffset(const QByteArray &data)
{
    if (data.size() < 12)
        return -1;
    const uchar *p = reinterpret_cast<const uchar *>(data.constData());
    const quint32 version = be32(p);
    if (version == 0x74746366u /* 'ttcf' */ || version == 0x774F4646u /* 'wOFF' */)
        return -1;
    const int numTables = be16(p + 4);
    if (numTables <= 0 || data.size() < 12 + numTables * 16)
        return -1;
    for (int i = 0; i < numTables; ++i) {
        const char *record = data.constData() + 12 + i * 16;
        if (qstrncmp(record, "OS/2", 4) != 0)
            continue;
        const uchar *raw = reinterpret_cast<const uchar *>(record);
        const quint32 offset = be32(raw + 8);
        const quint32 length = be32(raw + 12);
        if (length < 8 || offset + length > quint32(data.size()))
            return -1;
        return int(offset);
    }
    return -1;
}

quint16 widthClassOf(const QByteArray &data, int os2Offset)
{
    if (os2Offset < 0 || os2Offset + 8 > data.size())
        return 0;
    return be16(reinterpret_cast<const uchar *>(data.constData()) + os2Offset + 6);
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

// 按族名问 fontconfig 要字体文件路径。Qt 在 Linux 上本来就依赖 fontconfig，
// 但开发包不一定装了(见 CMakeLists.txt 里那段说明)，没编进来就返回空 => 跳过。
QString locateFontFile(const QString &family)
{
#ifdef TATOTERM_HAVE_FONTCONFIG
    const QByteArray utf8 = family.toUtf8();
    FcPattern *pattern = FcNameParse(reinterpret_cast<const FcChar8 *>(utf8.constData()));
    if (!pattern)
        return QString();
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    FcResult result = FcResultNoMatch;
    FcPattern *match = FcFontMatch(nullptr, pattern, &result);
    QString file;
    if (match) {
        FcChar8 *value = nullptr;
        if (FcPatternGetString(match, FC_FILE, 0, &value) == FcResultMatch && value)
            file = QString::fromUtf8(reinterpret_cast<const char *>(value));
        FcPatternDestroy(match);
    }
    FcPatternDestroy(pattern);
    return file;
#else
    Q_UNUSED(family);
    return QString();
#endif
}

} // namespace

void theme::normalizeCjkFontWidth()
{
    // 跟 theme.cpp 读的是同一个 key——这里直接读 QSettings，不动 theme.cpp 里那份
    // 懒加载缓存(那个缓存是给"每次构造 QFont 都要用"的场景准备的，跟这里的启动
    // 期一次性动作不是一回事)。
    const QString family =
        QSettings().value(QStringLiteral("appearance/cjkFontFamily")).toString().trimmed();
    if (family.isEmpty())
        return; // 没选：走兜底的 Noto Sans CJK SC，它的宽度声明本来就是 Normal

    const QString source = locateFontFile(family);
    if (source.isEmpty()) {
        qWarning() << "[theme] 定位中文字体文件失败，跳过宽度规范化:" << family;
        return;
    }

    const QByteArray data = readAll(source);
    const int os2 = os2TableOffset(data);
    const quint16 widthClass = widthClassOf(data, os2);
    if (os2 < 0 || widthClass == 0) {
        qWarning() << "[theme] 中文字体没有可改写的 OS/2 表(字体集合/网页字体?)，跳过宽度规范化:"
                   << source;
        return;
    }
    if (widthClass == kWidthClassNormal)
        return; // 本来就声明成正常宽度，Qt 不会做合成拉伸，不用管

    // 副本按"源文件路径+大小+修改时间"命名：换字体、或者字体文件本身更新了，
    // 哈希就变、自动重新生成；同一款字体只生成一次。
    const QFileInfo info(source);
    const size_t key = qHash(QStringLiteral("%1|%2|%3")
                                 .arg(info.absoluteFilePath())
                                 .arg(info.size())
                                 .arg(info.lastModified().toMSecsSinceEpoch()));
    const QString cacheDir =
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/normalized-fonts");
    QDir().mkpath(cacheDir);
    const QString suffix = info.suffix().isEmpty() ? QStringLiteral("ttf") : info.suffix();
    const QString cachePath = QStringLiteral("%1/%2-%3.%4")
                                  .arg(cacheDir, info.completeBaseName(),
                                       QString::number(qulonglong(key), 16), suffix);

    if (!QFile::exists(cachePath)) {
        QByteArray patched = data;
        // usWidthClass 是 OS/2 表里偏移 +6 的那个 uint16(大端)，只动这两个字节，
        // 表里的其它字段、glyf/CFF 的字形数据、head 里的 checksumAdjustment 都不碰
        // ——FreeType/fontconfig 装载时都不校验这两处的校验和，实测能正常加载渲染。
        patched[os2 + 6] = 0;
        patched[os2 + 7] = char(kWidthClassNormal);
        QFile out(cachePath);
        if (!out.open(QIODevice::WriteOnly) || out.write(patched) != patched.size()) {
            qWarning() << "[theme] 写中文字体副本失败，跳过宽度规范化:" << cachePath;
            return;
        }
    }

    if (QFontDatabase::addApplicationFont(cachePath) < 0) {
        qWarning() << "[theme] 注册中文字体副本失败，跳过宽度规范化:" << cachePath;
        return;
    }

    // 自检：注册完再问一次这个族名现在解析到的字体声明的是什么宽度。同族名的
    // 应用字体应该赢过系统字体；没赢(某些平台上应用字体的族名别名不生效)的话
    // 这里读回的还是原值，日志里能一眼看出来，而不是留个"看起来修好了"的假象。
    const QRawFont raw = QRawFont::fromFont(QFont(family));
    const QByteArray rawOs2 = raw.fontTable(QByteArrayLiteral("OS/2"));
    const quint16 applied =
        rawOs2.size() >= 8 ? be16(reinterpret_cast<const uchar *>(rawOs2.constData()) + 6) : 0;
    if (applied == kWidthClassNormal) {
        qInfo() << "[theme] 中文字体宽度已规范化(避免 Qt 对回退字体做合成横向拉伸):" << family
                << QStringLiteral("usWidthClass %1 -> %2").arg(widthClass).arg(applied) << source;
    } else {
        qWarning() << "[theme] 中文字体宽度规范化没生效(注册后仍是 usWidthClass"
                   << applied << ")，汉字可能还是被横向拉伸:" << family;
    }
}
