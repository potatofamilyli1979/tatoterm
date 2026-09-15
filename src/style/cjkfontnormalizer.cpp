// 中文字体宽度规范化——把 Qt 给"回退字体"做的合成横向拉伸消掉。
//
// 现象(用户报告)：设置-外观里"界面字体"选 Barlow Condensed(压缩体)、"中文字体"
// 选未来荧黑(Glow Sans SC Compressed，同样是款很窄的压缩体)，重启后汉字明显
// 不是那款瘦字体，而是**被拉宽**了；如果界面字体也选成未来荧黑就正常。
//
// 原因(这台机器上逐像素量出来的，不是猜的)：
//   * Qt 渲染文字时某个字符在当前字体里没有字形，就走"回退字体"。回退字体的
//     font engine 是按**请求里的 stretch(100%)** 建的，而字体文件自己在 OS/2
//     表里声明的 usWidthClass 是 2(ExtraCondensed=62.5%)，两者对不上时 Qt 会按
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
// 做法：把**当前生效的**中文字体复制一份、只改 OS/2 表里 usWidthClass 这一个
// 字段(改成 5=Normal)，再用 addApplicationFontFromData() 注册进本进程。同族名的
// 应用字体优先于系统字体，所以 QSS/headingFont() 里那个字体族列表一个字都不用改，
// 字形轮廓(真正的"瘦")也一个字节没动，只是让 Qt 不再自作主张去"补宽度"。
//
// 字体文件本身（不管是用户装的还是随包带的那款）都不改，只改内存里这份副本：
// 用户装的字体本来就不该动；随包那款的授权(OFL 1.1)虽然允许修改后分发，但改过的
// 字体不该当"原版"发出去，所以也只改内存。
//
// ── 内置那款：只能注册副本，不能"原版 + 副本"都注册(Qt 6.8 实测) ─────────────
// 以前 Linux 上是 registerBundledFonts() 先注册原版、这里再补注册一份副本，靠"同族名
// 晚注册的赢"。Qt 6.10 上成立，**Qt 6.8(Debian 13)上不成立**：原版和副本都是应用字体
// 时，回退渲染照样按原版的宽度声明拉伸。用独立探针在 Qt 6.8.2 / 6.10.2 上量
// "汉字宽"(40pt)当回退字体的墨迹宽度(当主字体是 122px)：
//     只注册原版                  6.8: 194px   6.10: 194px   (拉伸 1.59 倍)
//     先原版、后副本(以前的做法)  6.8: 194px   6.10: 122px
//     只注册副本                  6.8: 122px   6.10: 122px
//     先副本、后原版              6.8: 122px   6.10: 122px
//     系统装着原版 + 注册副本     6.8: 122px
// 所以内置那款在所有平台上都只注册副本(theme::normalizedBundledCjkFontData())；用户
// 自选的系统字体原版撤不掉，走最后一种，实测也能消掉拉伸。
//
// ── Windows(DirectWrite) 上光改 OS/2 不够 ───────────────────────────────────
// Qt 6.8 起 Windows 默认用 DirectWrite 字体数据库。同样是"Barlow Condensed ->
// Glow Sans SC"回退，汉字照样被横向拉伸 1.59 倍(墨迹 93px -> 148px，高度 37px
// 不变)，而上面那个 OS/2 副本**完全不起作用**。用独立探针把几种组合逐个量过：
//     只改 OS/2.usWidthClass            -> 148px（仍拉伸）
//     只把 name 表里的 "Compressed" 去掉 -> 148px（仍拉伸）
//     两处都改                          -> 93px（正常）
//     原版照旧注册 + 两处都改的副本      -> 93px（正常，Qt 挑中的是副本）
// 也就是说 DirectWrite 同时从 OS/2 和**名字**(样式名 "Compressed Regular"、族名
// "Glow Sans SC Compressed" 这类)两处推断"这是窄体"，两处都得改。Linux 上 Qt 只看
// OS/2，所以名字这一步只在 Windows 上做(见 stripWidthWordFromNames)：Linux 那边
// 行为保持不变，也避免用户在设置里按 "未来荧黑 Compressed" 这个族名选字体时，
// 改过名的副本匹配不上。
// GDI 字体引擎(QT_QPA_PLATFORM=windows:fontengine=gdi)下原版本身就不拉伸，但为了
// 一款字体换掉整个文字渲染引擎代价太大，没有走那条路。

#include "style/cjkfontnormalizer.h"

#include <QDebug>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QSettings>

#ifdef Q_OS_WIN
#include <QHash>
#include <QList>

#include <cstring>
#include <utility>
#endif

#include "style/theme.h"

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

#ifdef Q_OS_WIN
// 在 sfnt 表目录里找任意一张表(os2TableOffset 的通用版)，长度写进 *length。
// 字体集合/网页字体同样不支持，返回 -1。
int sfntTableOffset(const QByteArray &data, const char *tag, quint32 *length)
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
        if (qstrncmp(record, tag, 4) != 0)
            continue;
        const uchar *raw = reinterpret_cast<const uchar *>(record);
        const quint32 offset = be32(raw + 8);
        const quint32 len = be32(raw + 12);
        if (offset + len > quint32(data.size()))
            return -1;
        *length = len;
        return int(offset);
    }
    return -1;
}

// 把 name 表里的宽度字样 "Compressed" 删掉，重排字符串存储区。原因见文件头
// "Windows(DirectWrite) 上光改 OS/2 不够"那一节。
//
// 实测对内置字体的效果：
//   族名   "Glow Sans SC Compressed" / "未来荧黑 Compressed" -> "Glow Sans SC" / "未来荧黑"
//   样式名 "Compressed Regular" -> "Regular"
//   PostScript 名 "GlowSansSC-Compressed-Regular" -> "GlowSansSC-Regular"
// 字体选择框里因此不会冒出奇怪的族名(诊断时试过等长替换成 "Xompressed"，能修好
// 拉伸，但族名就成了 "Glow Sans SC Xompressed"，不能那样发布)。
//
// 两个容易写错的地方：
//   * 多条记录常常**共用同一段存储**。逐条重写而不去重，总长度可能反而超过原表，
//     所以写回时按内容去重。字符串只会变短，去重后原表长度一定装得下，表目录不用动。
//   * Mac 平台(platform 1)的记录不一定是 ASCII——这款字体的中文族名就是 GB2312 字节。
//     按 Latin-1 解码再编码回去是逐字节无损的，但**不能用 QString::simplified()
//     收拾空格**：它把 0xA0/0x85 也当空白，GBK 字符的第二个字节正好可能是这两个值。
//     所以只删四种精确形式，不做任何空白规整。
//
// 只处理实测过的 "Compressed" 这一个词。用户自选的字体如果名字里是 "Condensed"/
// "Narrow" 之类，要等"用户自选字体在 Windows 上定位文件"那条路补上之后再一并验证
// ——现在那条路在 Windows 上本来就不会走到这里(locateFontFile 依赖 fontconfig)。
//
// 表结构有任何对不上的地方就原样返回，一个字节都不动。
QByteArray stripWidthWordFromNames(const QByteArray &data)
{
    quint32 tableLen = 0;
    const int t = sfntTableOffset(data, "name", &tableLen);
    if (t < 0 || tableLen < 6)
        return data;
    const uchar *p = reinterpret_cast<const uchar *>(data.constData()) + t;
    const int count = be16(p + 2);
    const int storage = be16(p + 4);
    if (6 + count * 12 > int(tableLen) || storage > int(tableLen))
        return data;

    struct NameRecord
    {
        quint16 platform;
        QByteArray bytes;
    };
    QList<NameRecord> records;
    records.reserve(count);
    for (int i = 0; i < count; ++i) {
        const uchar *r = p + 6 + i * 12;
        const int len = be16(r + 8);
        const int off = be16(r + 10);
        if (storage + off + len > int(tableLen))
            return data;
        records.append({be16(r), QByteArray(reinterpret_cast<const char *>(p + storage + off), len)});
    }

    const QString word = QStringLiteral("Compressed");
    bool changed = false;
    for (NameRecord &record : records) {
        // platform 0(Unicode)/3(Windows) 是 UTF-16BE，其余按单字节处理。
        const bool utf16 = record.platform == 0 || record.platform == 3;
        QString text;
        if (utf16) {
            const uchar *b = reinterpret_cast<const uchar *>(record.bytes.constData());
            for (int i = 0; i + 1 < record.bytes.size(); i += 2)
                text.append(QChar(be16(b + i)));
        } else {
            text = QString::fromLatin1(record.bytes);
        }
        if (!text.contains(word))
            continue;

        QString stripped = text;
        stripped.remove(QStringLiteral("-") + word); // PostScript 名、以及嵌着它的唯一标识(nameID 3)
        stripped.remove(QStringLiteral(" ") + word); // "Glow Sans SC Compressed"
        stripped.remove(word + QStringLiteral(" ")); // "Compressed Regular"
        stripped.remove(word);
        if (stripped.isEmpty())
            stripped = QStringLiteral("Regular");

        QByteArray encoded;
        if (utf16) {
            encoded.reserve(stripped.size() * 2);
            for (QChar c : std::as_const(stripped)) {
                encoded.append(char(c.unicode() >> 8));
                encoded.append(char(c.unicode() & 0xFF));
            }
        } else {
            encoded = stripped.toLatin1();
        }
        record.bytes = encoded;
        changed = true;
    }
    if (!changed)
        return data;

    QByteArray table = data.mid(t, int(tableLen));
    uchar *w = reinterpret_cast<uchar *>(table.data());
    QHash<QByteArray, int> placed;
    QByteArray newStorage;
    for (int i = 0; i < records.size(); ++i) {
        const QByteArray &bytes = records.at(i).bytes;
        int off = placed.value(bytes, -1);
        if (off < 0) {
            off = int(newStorage.size());
            placed.insert(bytes, off);
            newStorage.append(bytes);
        }
        uchar *r = w + 6 + i * 12;
        r[8] = uchar(bytes.size() >> 8);
        r[9] = uchar(bytes.size() & 0xFF);
        r[10] = uchar(off >> 8);
        r[11] = uchar(off & 0xFF);
    }
    if (storage + newStorage.size() > int(tableLen))
        return data;
    std::memcpy(w + storage, newStorage.constData(), size_t(newStorage.size()));
    std::memset(w + storage + newStorage.size(), 0, size_t(int(tableLen) - storage - int(newStorage.size())));

    QByteArray result = data;
    result.replace(t, int(tableLen), table);
    return result;
}
#endif // Q_OS_WIN

QByteArray readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

// 按族名问 fontconfig 要**已安装**字体的文件路径。Qt 在 Linux 上本来就依赖
// fontconfig，但开发包不一定装了(见 CMakeLists.txt 里那段说明)，没编进来就返回空。
//
// **必须确认匹配到的真的是这个族**：FcFontMatch() 对不存在的族名不会返回空，
// 而是给你"最接近的"那款（实测请求"TatoTerm 测试用不存在的字体"会拿到
// /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc）。不判断的话我们会
// 把一款**无关字体**的副本改掉宽度再注册进去，日志里还写着"已规范化: ← 那个
// 并不存在的名字"——比不做还槽。所以拿匹配结果身上声明的 FC_FAMILY 跟请求比
// 一次：真实安装的字体那儿会列全它所有的名字（同一款字体往往同时有中文名和
// 英文名，实测请求"未来荧黑"命中的文件声明着 [未来荧黑][Glow Sans SC][未来荧黑
// Compressed][Glow Sans SC Compressed]），比得上就算命中。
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
        bool sameFamily = false;
        for (int i = 0; !sameFamily; ++i) {
            FcChar8 *name = nullptr;
            if (FcPatternGetString(match, FC_FAMILY, i, &name) != FcResultMatch)
                break;
            sameFamily = family.compare(QString::fromUtf8(reinterpret_cast<const char *>(name)),
                                        Qt::CaseInsensitive)
                == 0;
        }
        FcChar8 *value = nullptr;
        if (sameFamily && FcPatternGetString(match, FC_FILE, 0, &value) == FcResultMatch && value)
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

// 一份待规范化的字体数据。description 只用于日志。
struct FontSource
{
    QString description;
    QByteArray data;
};

// 自检：同一串汉字"当主字体"和"接在 Barlow Condensed 后面当回退字体"两种情况下的排版
// 宽度之比，就是 Qt 对回退字体做的合成横向拉伸倍数(没规范化的压缩体约 1.59，生效是 1.00)。
//
// **不能用 QRawFont 读 OS/2.usWidthClass 来判断**：Qt 6.8 上它两个方向都会误报——内置
// 字体原版和副本都注册成应用字体时读到 5(看着生效了)，回退照样拉伸 1.59 倍；系统里装着
// 原版、程序注册副本时读到 2(看着没生效)，回退其实已经正常。排版宽度量的就是用户看到的
// 东西：跟逐像素量墨迹宽度的结果在 Qt 6.8 / 6.10 上各种注册组合里全部一致。
//
// 返回比值；Barlow Condensed 没注册上(没有拉丁主字体可比)时返回 0。
qreal fallbackStretchRatio(const QString &family)
{
    static const QString kLatin = QStringLiteral("Barlow Condensed");
    if (!QFontDatabase::hasFamily(kLatin))
        return 0;
    const QString text = QStringLiteral("汉字宽");
    const qreal primary = QFontMetricsF(QFont(QStringList{family}, 40)).horizontalAdvance(text);
    const qreal fallback = QFontMetricsF(QFont(QStringList{kLatin, family}, 40)).horizontalAdvance(text);
    return primary > 0 ? fallback / primary : 0;
}

void reportStretch(const QString &family, const QString &description)
{
    const qreal ratio = fallbackStretchRatio(family);
    if (ratio <= 0) {
        qInfo() << "[theme] 没法自检中文字体宽度(Barlow Condensed 没注册上):" << family << description;
    } else if (ratio < 1.05) {
        qInfo() << "[theme] 中文字体宽度已规范化(回退渲染不再横向拉伸):" << family << description;
    } else {
        qWarning().noquote() << QStringLiteral("[theme] 中文字体宽度规范化没生效，回退渲染仍被横向拉伸 %1 倍:")
                                    .arg(ratio, 0, 'f', 2)
                             << family << description;
    }
}

// 把一份字体数据的 OS/2.usWidthClass 改成 Normal 并注册进本进程。
// reportFamily 是自检时拿来问"现在这个族名解析到的是什么宽度"的族名。
void normalizeAndRegister(const FontSource &source, const QString &reportFamily)
{
    const QByteArray &data = source.data;
    const int os2 = os2TableOffset(data);
    const quint16 widthClass = widthClassOf(data, os2);
    if (os2 < 0 || widthClass == 0) {
        qWarning() << "[theme] 中文字体没有可改写的 OS/2 表(字体集合/网页字体?)，跳过宽度规范化:"
                   << source.description;
        return;
    }
    if (widthClass == kWidthClassNormal)
        return; // 本来就声明成正常宽度，Qt 不会做合成拉伸，不用管

    // 只动 OS/2 表里偏移 +6 的那个 uint16(大端)，表里其它字段、glyf/CFF 的
    // 字形数据、head 里的 checksumAdjustment 都不碰——FreeType/fontconfig 装载时
    // 都不校验这两处的校验和，实测能正常加载渲染。改完直接
    // addApplicationFontFromData() 注册，**不落盘**：以前会在缓存目录里写一份
    // 8MB 的副本(还要算路径+大小+mtime 的哈希)，而 Qt 本来就会自己保管这份数据，
    // 没必要占用户的磁盘。
    QByteArray patched = data;
    patched[os2 + 6] = 0;
    patched[os2 + 7] = char(kWidthClassNormal);
#ifdef Q_OS_WIN
    patched = stripWidthWordFromNames(patched);
#endif
    if (QFontDatabase::addApplicationFontFromData(patched) < 0) {
        qWarning() << "[theme] 注册中文字体副本失败，跳过宽度规范化:" << source.description;
        return;
    }

    reportStretch(reportFamily, source.description);
}

} // namespace

QByteArray theme::normalizedBundledCjkFontData()
{
    QByteArray data = readAll(QString::fromLatin1(theme::kCjkFontResource));
    const int os2 = os2TableOffset(data);
    const quint16 widthClass = widthClassOf(data, os2);
    if (os2 < 0 || widthClass == 0) {
        qWarning() << "[theme] 内置中文字体没有可改写的 OS/2 表，退回注册原版:" << theme::kCjkFontResource;
        return QByteArray();
    }
    if (widthClass != kWidthClassNormal) {
        data[os2 + 6] = 0;
        data[os2 + 7] = char(kWidthClassNormal);
    }
#ifdef Q_OS_WIN
    // DirectWrite 还会从名字里的 "Compressed" 推断窄体，Windows 上名字也得改(见文件头)。
    const QByteArray stripped = stripWidthWordFromNames(data);
    if (stripped == data)
        qWarning() << "[theme] 内置中文字体 name 表没能去掉 \"Compressed\"，汉字可能仍被横向拉伸";
    data = stripped;
#endif
    qInfo() << "[theme] 内置中文字体只注册规范化副本:"
            << QStringLiteral("usWidthClass %1 -> %2").arg(widthClass).arg(kWidthClassNormal);
    return data;
}

void theme::normalizeCjkFontWidth()
{
    // 跟 theme.cpp 读的是同一个 key——这里直接读 QSettings，不动 theme.cpp 里那份
    // 懒加载缓存(那个缓存是给"每次构造 QFont 都要用"的场景准备的，跟这里的启动
    // 期一次性动作不是一回事)。
    const QString chosen =
        QSettings().value(QStringLiteral("appearance/cjkFontFamily")).toString().trimmed();
#ifdef Q_OS_WIN
    // Windows：内置那款在 registerBundledFonts() 里已经**只注册了规范化副本**，这里
    // 不再注册第二份。用户选的是系统里别的字体时，没有 fontconfig 定位不到字体文件，
    // 不做规范化——非压缩体(微软雅黑之类)本来就不会被拉伸。原来这里一律按 Linux 的
    // 路子走，结果连"选的就是内置那款(未来荧黑)"也报成"在本机找不到"。
    if (!chosen.isEmpty())
        qInfo() << "[theme] 中文字体:" << chosen << "(Windows 上只对内置中文字体做宽度规范化)";
    return;
#else
    const QString bundledFamily = theme::defaultCjkFontFamily();

    // 内置那款在 registerBundledFonts() 里已经**只注册了规范化副本**(不能原版、副本都
    // 注册，Qt 6.8 上那样不生效，见文件头)，这里只自检。
    if (!bundledFamily.isEmpty())
        reportStretch(bundledFamily, QString::fromLatin1(theme::kCjkFontResource));

    // 用户选的是系统里装着的字体：原版在 fontconfig 里撤不掉，只能再注册一份副本，
    // 实测 Qt 6.8 上这样能消掉回退拉伸(见文件头最后一行)。

    if (!chosen.isEmpty()) {
        const QString path = locateFontFile(chosen);
        if (path.isEmpty()) {
            // 用户选的那款在本机已经没有了（卸载了、或者拷配置文件换了机器）。
            // 不用怕：回退链里固定接的内置那款会接管，见 applyFontFamilyOverride()。
            qInfo() << "[theme] 用户选中文字体在本机找不到，由内置中文字体兜底:" << chosen
                    << "->" << bundledFamily;
        } else if (path.startsWith(QLatin1Char(':'))) {
            // fontconfig 找回来的是 Qt 内存里注册的应用字体(路径形如 ":qmemoryfonts/5")，
            // 也就是内置那款——用户选的正是它的另一个族名(比如"未来荧黑")。它已经是规范化
            // 副本，不用再注册；以前这里拿伪路径去读文件，读不出来，报一条"没有可改写的
            // OS/2 表"的误导警告。
            reportStretch(chosen, QStringLiteral("内置中文字体"));
        } else {
            normalizeAndRegister({path, readAll(path)}, chosen);
        }
    }
#endif
}
