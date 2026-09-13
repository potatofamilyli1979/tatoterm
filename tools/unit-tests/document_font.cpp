// 「设置 · 外观 · 文档字体」的检查：知识库里的文档正文——编辑器的**普通(预览)
// 模式与源码模式**，以及**团队共享那一边的只读正文**——必须用同一个字体，而且
// 这个字体要跟着设置项走。
//
// 背景（用户反馈）：同一个文档在"普通"和"源码"两个模式下字体不一样——普通模式
// 自己没有 font-family，顺着 QSS 顶部那条 QWidget 规则用了界面字体
// （Barlow Condensed 14px），源码模式写死"IBM Plex Mono, monospace 12px"，
// 切一下模式就换一副面孔；团队共享那边的正文跟着界面字体走，同一个文档换
// 个入口看也是另一个样子。修法是把三者收敛到 QSS 里**同一条**声明
// （assets/qss/tatoterm-light.qss 的
// `#EditorSource, #EditorPreview, #KbSharedBody { … }`），再让
// theme::applyDocumentFontOverride() 按设置项改写那一条。
//
// 这条链子断在哪一环都不会报错、不会崩，只会"看起来还是两个字体"或"设置点了
// 没反应"，所以固定这几条断言：
//   1. 默认（什么都没设）时，三处拿到的字体族、字号完全一致，且就是改动之前
//      源码模式那套（"IBM Plex Mono" + monospace 兜底）；
//   2. 设过一款文档字体后，**三处一起**变成那一款（不是只改一个）；
//   3. 这一款改的只是文档正文，界面字体那条 Barlow 声明不受影响；
//   4. defaultDocumentFontFamily() 是设置页下拉框的初始值，必须是本机真实
//      存在的族名（否则下拉框会指着一个装不上的字体）。
//
// 跑法（两种模式，必须在**两个进程**里跑：theme.cpp 里那几个值是函数内 static，
// 第一次读就缓存住了，同一个进程里改不了）：
//   tools/build_against_app.sh tools/unit-tests/document_font.cpp /tmp/document_font
//   QT_QPA_PLATFORM=offscreen /tmp/document_font            # 默认（什么都没设）
//   QT_QPA_PLATFORM=offscreen /tmp/document_font chosen     # 设过一款文档字体
#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTextBrowser>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdio>

#include "style/theme.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
           detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

// 从整份样式表里抠出文档字体那一条 font-family 声明（值本身，不含
// "font-family:" 前缀和分号），专门盯**几个 objectName 共用的那一条规则**。
// 不写死选择器列表的完整文本（以后再加一个共用这条声明的 objectName 时，这个
// 测试不用跟着改）：锚定开头的 "#EditorSource," 再往后找 `{`。
static QString documentDeclaration(const QString &qss)
{
    const int selectorStart = qss.indexOf(QStringLiteral("#EditorSource,"));
    if (selectorStart < 0)
        return QString();
    const int brace = qss.indexOf(QLatin1Char('{'), selectorStart);
    const int declStart = brace < 0 ? -1 : qss.indexOf(QStringLiteral("font-family:"), brace);
    const int declEnd = declStart < 0 ? -1 : qss.indexOf(QLatin1Char(';'), declStart);
    if (brace < 0 || declStart < 0 || declEnd < 0)
        return QString();
    return qss.mid(declStart, declEnd - declStart).trimmed();
}

int main(int argc, char **argv)
{
    // 跟 bundled_font.cpp 一样：沙箱配置目录，且必须排在所有 QSettings 读取之前。
    const QString sandbox = QStringLiteral("/tmp/tatoterm-document-font-test");
    QDir(sandbox).removeRecursively();
    QDir().mkpath(sandbox);
    qputenv("XDG_CONFIG_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_DATA_HOME", sandbox.toLocal8Bit());
    qputenv("XDG_CACHE_HOME", sandbox.toLocal8Bit());

    QApplication app(argc, argv);
    setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));

    const QString mode = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("default");
    // 挑一款本机**一定装得上**、且默认用不到的等宽字体当"用户选的文档字体"。
    // 不用 "IBM Plex Mono"：它既是默认首选族，开发机上又恰好装了，于是"按设置改了"
    // 跟"默认就是它"分不出来。
    const QString chosen = QStringLiteral("DejaVu Sans Mono");
    if (mode == QStringLiteral("chosen")) {
        QSettings settings;
        settings.setValue(QStringLiteral("appearance/documentFontFamily"), chosen);
        settings.sync();
        printf("[信息] 模式 chosen：假装用户在「外观 · 文档字体」里选了「%s」\n", qPrintable(chosen));
    } else {
        printf("[信息] 模式 default：什么设置都没写过（相当于全新安装）\n");
    }

    theme::registerBundledFonts();
    theme::applyBasePalette(app);
    theme::applyStyleSheet(app);
    const QString qss = app.styleSheet();

    // ── 1) 文档正文那几处共用同一条声明 ──
    const QString declaration = documentDeclaration(qss);
    check(!declaration.isEmpty(),
          QStringLiteral("样式表里有一条 #EditorSource 开头、文档正文共用的字体声明"),
          declaration);
    if (declaration.isEmpty()) {
        printf("\n有失败项：%d 项失败\n", g_failures);
        return 1;
    }
    // 选择器列表里必须列全三处：编辑器两个模式 + 团队共享那一边的只读正文。
    {
        const int selectorStart = qss.indexOf(QStringLiteral("#EditorSource,"));
        const int brace = qss.indexOf(QLatin1Char('{'), selectorStart);
        const QString selectorList = qss.mid(selectorStart, brace - selectorStart);
        for (const QString &name : {QStringLiteral("#EditorSource"), QStringLiteral("#EditorPreview"),
                                    QStringLiteral("#KbSharedBody")}) {
            check(selectorList.contains(name),
                  QStringLiteral("共用那条声明的选择器列表里有 %1").arg(name), selectorList);
        }
    }
    // 顺手确认这几个 objectName 各自**没有**再单独声明一份 font-family：又写一份的话
    // 就是"改一条漏一条"，正是这次要消灭的那个坑。
    // 找的是"行首就是选择器"的那条独立规则（QSS 里写成 "\n#EditorSource {"），
    // 因为共用的那条是写成选择器列表的——它里面的 "#EditorPreview {" 只是个子串，
    // 不算独立规则（第一版没区分，误报）。
    for (const QString &name : {QStringLiteral("#EditorSource"), QStringLiteral("#EditorPreview"),
                                QStringLiteral("#KbSharedBody")}) {
        const int start = qss.indexOf(QLatin1Char('\n') + name + QStringLiteral(" {"));
        if (start < 0)
            continue;
        const int end = qss.indexOf(QLatin1Char('}'), start);
        check(end < 0 || !qss.mid(start, end - start).contains(QStringLiteral("font-family")),
              QStringLiteral("%1 自己没有再声明一次 font-family").arg(name));
    }

    // ── 2) 默认族名必须是本机真实存在的（设置页下拉框的初始值）──
    const QString resolvedDefault = theme::defaultDocumentFontFamily();
    check(QFontDatabase::families().contains(resolvedDefault),
          QStringLiteral("defaultDocumentFontFamily() 是本机真实存在的一族"),
          QStringLiteral("解析结果「%1」").arg(resolvedDefault));

    // ── 3) 落到真控件上：三处字体一致 ──
    QWidget host;
    auto *layout = new QVBoxLayout(&host);
    auto *source = new QPlainTextEdit(&host);
    source->setObjectName(QStringLiteral("EditorSource"));
    auto *preview = new QTextEdit(&host);
    preview->setObjectName(QStringLiteral("EditorPreview"));
    auto *sharedBody = new QTextBrowser(&host); // 团队共享那一边的只读正文
    sharedBody->setObjectName(QStringLiteral("KbSharedBody"));
    layout->addWidget(source);
    layout->addWidget(preview);
    layout->addWidget(sharedBody);
    host.show();
    QCoreApplication::processEvents();

    const QFont sourceFont = source->font();
    const QFont previewFont = preview->font();
    const QFont sharedFont = sharedBody->font();
    const QString sourceFamilies = sourceFont.families().join(QStringLiteral(", "));
    const QString previewFamilies = previewFont.families().join(QStringLiteral(", "));
    const QString sharedFamilies = sharedFont.families().join(QStringLiteral(", "));
    check(sourceFont.families() == previewFont.families(),
          QStringLiteral("普通模式与源码模式的字体族完全一致"),
          QStringLiteral("源码「%1」 vs 普通「%2」").arg(sourceFamilies, previewFamilies));
    check(sourceFont.families() == sharedFont.families(),
          QStringLiteral("共享浏览的只读正文与编辑器用同一套字体族"),
          QStringLiteral("编辑器「%1」 vs 共享「%2」").arg(sourceFamilies, sharedFamilies));
    check(sourceFont.pixelSize() > 0 && sourceFont.pixelSize() == previewFont.pixelSize() &&
              sourceFont.pixelSize() == sharedFont.pixelSize(),
          QStringLiteral("三处字号也一致（同一个文档换个模式/入口看不该变大小）"),
          QStringLiteral("源码 %1px、普通 %2px、共享 %3px")
              .arg(sourceFont.pixelSize())
              .arg(previewFont.pixelSize())
              .arg(sharedFont.pixelSize()));

    if (mode == QStringLiteral("chosen")) {
        // ── 4) 设置真的生效，而且是"三处一起改" ──
        check(theme::uiDocumentFontFamily() == chosen,
              QStringLiteral("设置项读回来就是写进去的那一款"), theme::uiDocumentFontFamily());
        check(sourceFont.families().value(0) == chosen,
              QStringLiteral("源码模式用的是用户选的那一款"), sourceFamilies);
        check(previewFont.families().value(0) == chosen,
              QStringLiteral("普通模式用的是同一款（不是只有源码模式改了）"), previewFamilies);
        check(sharedFont.families().value(0) == chosen,
              QStringLiteral("共享知识库的正文也跟着一起变了"), sharedFamilies);
        // 界面字体那条声明不能被带偏：文档字体只改文档正文。
        check(qss.contains(QStringLiteral("font-family: \"Barlow Condensed\"")),
              QStringLiteral("界面字体那条 Barlow 声明没被文档字体改写"));
    } else {
        // ── 4') 默认就是改动之前源码模式那套，三处都跟着它 ──
        check(sourceFont.families().value(0) == QStringLiteral("IBM Plex Mono"),
              QStringLiteral("默认（没设过）时首选族还是源码模式原来的 IBM Plex Mono"),
              sourceFamilies);
        check(sourceFont.families().contains(QStringLiteral("monospace")),
              QStringLiteral("默认候选族里有 monospace 兜底（首选族缺了还能退到系统等宽）"),
              sourceFamilies);
        check(declaration.contains(QStringLiteral("\"IBM Plex Mono\"")) &&
                  declaration.contains(QStringLiteral("monospace")),
              QStringLiteral("样式表里那条声明就是 IBM Plex Mono + monospace"), declaration);
    }

    printf("\n%s：%d 项失败\n", g_failures == 0 ? "全部通过" : "有失败项", g_failures);
    return g_failures == 0 ? 0 : 1;
}
