#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>
#include <functional>

class QApplication;
class QPainter;
class QRect;
class QPushButton;
class QWidget;

// Industry 设计系统的浅色调色板/间距/字号/尺寸常量——色值/间距/圆角这些
// 一律照抄自设计系统本身的 token 源文件
// design/TatoTerm 跨平台工具设计/_ds/industry-9c9fca12-a3b1-4ea6-95fa-56bfb86e20b3/styles.css
// (:root 里的 --color-*/--space-*/--radius-*/--shadow-*)，不要自己近似或
// 改动；跟具体 App 布局相关的尺寸(tab 宽度、面板宽度等)取自设计稿的
// design/TatoTerm 跨平台工具设计/design/TatoTerm 尺寸标注.dc.html，两者
// 来源不同、放在一起是为了用着方便。
//
// 圆角:styles.css 里 --radius-md 等 token 本身是 2/4/7px，但样式表末尾
// ".card, .btn, .input, .tag, .seg, .dialog { border-radius: 0; }" 覆盖
// 回了 0——TatoTerm 实际呈现(以及尺寸标注里"圆角 0 — 全部方角"这条)用的
// 是覆盖后的效果，所以这里直接按 0 处理，不重复实现两层圆角再覆盖。
//
// 深色模式:bg()/surface()/text()(以及派生的 textAlpha 等)跟着系统深浅色
// 偏好变，见 theme.cpp 里这几个函数的实现 + watchColorScheme()。accent
// 色阶/neutral 色阶这些数值仍然是写死的浅色版本——accent() 本身两套主题
// 用的是同一个值(跟设计稿 tokens.h 一致，蓝色不分深浅)，但 accent100/
// accent700 这类"给深浅底强调用"的具体色阶点，深色模式下设计稿换了完全
// 不同的色阶位置(比如强调文字浅色用 accent700，深色用的是 accent400)，
// 这套语义映射这一轮只在 QSS 里做了(assets/qss/tatoterm-dark.qss)，
// 没有回填到这几个 C++ 色阶访问器上，自绘控件里如果直接拿 accent700()
// 之类的当强调色用，深色模式下颜色不会跟着换——范围小、影响可控，先不
// 展开成对每一级色阶都做深浅两份。
namespace theme
{

// 这三个不是 inline 常量——会跟着系统深浅色变(见 theme.cpp 的实现 +
// watchColorScheme())，自绘控件(TabItem/HoverRowDelegate/FilterRow 等)
// 在 paintEvent 里直接调用这几个函数拿到的就是当前生效的颜色，不需要
// 自己关心深浅色状态。textAlpha()/dividerColor()/tableRuleColor() 是在
// text() 基础上算透明度，跟着一起变，不用单独处理。
QColor bg();
QColor surface();
QColor text();

// 无障碍高对比度模式（appearance/colorScheme=high-contrast）：黑底白字 +
// 黄色强调，忽略系统深浅色。QSS 另加一串覆盖规则；自绘控件通过 bg()/text()/
// accent() 也能拿到对应颜色。
bool highContrast();

// accent 色阶(100-900)，OKLCH 生成的等视觉权重色阶——100-300 用于浅色底纹/
// hover/细边框，500 是基准色(未在 UI 里直接用到，仍收录以保持色阶完整)，
// 700-900 用于文字/深色底上的强调、按下态。accent() 本身即 accent-600 之外
// 的品牌基准色(#5980a6，色阶里没有单列，等价于设计稿里裸的 --color-accent)。
QColor accent();
inline QColor accent100() { return QColor(0xee, 0xf6, 0xff); }
inline QColor accent200() { return QColor(0xd6, 0xeb, 0xff); }
inline QColor accent300() { return QColor(0xb5, 0xd9, 0xfd); }
inline QColor accent400() { return highContrast() ? QColor(0xff, 0xd4, 0x00) : QColor(0x94, 0xbc, 0xe3); }
inline QColor accent500() { return QColor(0x74, 0x9d, 0xc4); }
inline QColor accent600() { return QColor(0x59, 0x7e, 0xa3); } // btn-primary:hover
inline QColor accent700()
{
    return highContrast() ? QColor(0xff, 0xd4, 0x00) : QColor(0x41, 0x61, 0x80);
} // btn-primary:active / 小字强调
inline QColor accent800() { return QColor(0x2c, 0x45, 0x5d); }
inline QColor accent900() { return QColor(0x1d, 0x2d, 0x3d); } // 终端墨底

// neutral 色阶，用于 tag-neutral 等中性底纹。
inline QColor neutral100() { return QColor(0xf5, 0xf5, 0xf8); }
inline QColor neutral200() { return QColor(0xe7, 0xe7, 0xea); }
inline QColor neutral300() { return QColor(0xd4, 0xd4, 0xd7); }
inline QColor neutral400() { return QColor(0xb7, 0xb7, 0xba); }
inline QColor neutral500() { return QColor(0x98, 0x98, 0x9b); }
inline QColor neutral600() { return QColor(0x7a, 0x7a, 0x7d); }
inline QColor neutral700() { return QColor(0x5d, 0x5d, 0x60); }
inline QColor neutral800() { return QColor(0x42, 0x42, 0x44); }
inline QColor neutral900() { return QColor(0x2b, 0x2b, 0x2d); }

// 设计稿里大量使用 color-mix(in srgb, var(--color-text) NN%, transparent)
// 这种"叠加在背景上的半透明文本色"写法——这里直接用同样 alpha 的 QColor
// 近似，视觉效果足够接近，不需要真的做颜色混合计算。
QColor textAlpha(int percent);
QColor dividerColor();   // text 16%，1px 发线分隔用
QColor tableRuleColor(); // text 8%，表格行线用

// 转成 Qt 样式表能直接使用的 rgba(...) 写法。
QString cssRgba(const QColor &color);

// 间距刻度(逻辑像素，四舍五入到整数)——原始刻度是 3.4 的倍数。函数而不是
// constexpr 是"外观 · 信息密度"那一轮留下的历史遗留：曾经按 densityFactor()
// 缩放，实测哪怕 ±35% 也感知不到差异(kSpace1-8 只是间距/内边距，真正决定
// 观感密度的行高/面板宽度这类结构性常量故意没有一起缩放，纯间距的可调
// 空间本来就小)，已经把这个功能整个撤掉——kSpace1() 这些现在就是包一层
// 函数调用的字面量，不再读任何设置。留着函数形态而不是改回 constexpr 是
// 因为全项目 38 个文件、211 处调用点已经是 theme::kSpaceN() 这种函数调用
// 写法，改回常量得把这些调用点全部再动一遍，得不偿失。
int kSpace1();
int kSpace2();
int kSpace3();
int kSpace4();
int kSpace6();
int kSpace8();

// 主窗口骨架尺寸。
constexpr int kTopBarHeight = 40;
constexpr int kIconRailWidth = 54;
constexpr int kGroupPanelWidth = 236;
constexpr int kDetailPanelWidth = 266;
constexpr int kDocListWidth = 268; // 知识库文档列表列(#DocList)，见 assets/qss
constexpr int kStatusBarHeight = 28;

constexpr int kConnectionTabWidth = 90;
constexpr int kConnectionTabCollapsedWidth = 36;
// tab 里多了一个 14px 的发行版图标（见 app/tabitem.cpp），下限跟着加宽
// ——不然 "SSH + 图标 + 四个汉字" 就顶到下限，标题会被省略成"腾…量"。
// 上限也放宽一点：连接名通常比 user@host 长，260 时稍长的中文名就开始省略。
constexpr int kSessionTabMinWidth = 160;
constexpr int kSessionTabMaxWidth = 280;
constexpr int kNewTabButtonWidth = 30;

constexpr int kWindowButtonWidth = 28;
constexpr int kWindowButtonHeight = 22;

constexpr int kDefaultWindowWidth = 1280;
constexpr int kDefaultWindowHeight = 768;
constexpr int kMinWindowWidth = 960;
constexpr int kMinWindowHeight = 600;

// 圆角:styles.css 的组件覆盖规则把卡片/按钮/输入框/tab 全部按 0 处理，
// 见文件顶部说明——这里就不重复定义 --radius-sm/md/lg 三档了，全局用 0。
constexpr int kCornerRadius = 0;

// --shadow-lg 对应的阴影色(color-mix(#2b2b2d NN%, transparent) 近似)，NN 就是
// 下面的 kWindowShadowStrength。设计 token 原文是"0 12px 32px"(向下偏移)，但
// 实测反馈窗口/弹窗的阴影不应该偏向一侧，改成四周均匀扩散——怎么画见
// paintWindowShadow()。
//
// 强度从 0.22 调到 0.16(用户反馈"阴影有点大")：扩散半径同时收到 14px，叠在一
// 起才够"小一号"。只减强度会显得灰而不窄，只收范围又会在同一个距离上更浓。
//
// 改这个值之前先看一眼下面 kWindowShadowMargin 那段：KDE 下"窗口外那圈"很可能
// 根本不是我们画的，而是 Kvantum 之类的 QStyle 主题引擎画在窗口绘制区里的。
constexpr double kWindowShadowStrength = 0.16;
inline QColor shadowLgColor()
{
    return QColor(0x2b, 0x2b, 0x2d, static_cast<int>(255 * kWindowShadowStrength));
}

// SessionWindow 是 WA_TranslucentBackground 的无边框窗口，真正可见的内容
// (TopBar+tab 内容)包在里面一层 m_card 里，四周留出这一圈透明边距——它是可
// 拖拽缩放窗口的抓取区(GNOME/Mutter 对无边框窗口不会自己补一圈这个东西，见
// sessionwindow.cpp 的 edgeAt()，那边直接拿这个常量当 kResizeMargin)，投影
// (见 kWindowShadowStrength)也画在这一圈里。
//
// 留多宽曾经被折腾过一轮（24 -> 10 -> 又回到 24）：用户看到"窗口外侧多了一圈
// 半透明边框"，在 GNOME 下正常、KDE 下明显，而且改这个常量那圈的宽窄会跟着变
// （大边/小边），所以当时当成我们自己的投影在改。**后来查明真凶是 Kvantum 主题
// 引擎**：它是 QStyle，画的窗口阴影落在**窗口自己的绘制区域**里，也就是我们留的
// 这圈透明边距上——于是改边距确实会改那圈的宽窄，但根本不关我们投影的事。
//
// 2026-10-20 从 24 收到 14（中间试过 16、10）：这次是明确的观感要求，跟上面那次
// 误判无关。真正让用户觉得"阴影不自然"的其实是**衰减曲线**（二次 → 高斯，见
// paintWindowShadow()），半径只是顺手收紧。**代价**是边缘拖拽缩放区跟着变成
// 14px(sessionwindow.h 的 kResizeMargin 直接等于这个值)——再窄下去就该把两个值
// 拆开了。
//
// 教训（下次别再白改）：这类"窗口外多出来的东西"先在**用户的真实启动路径**下测
// （从 KDE 菜单启动，环境里带那套 QStyle 主题；从终端直接跑是
// QT_QPA_PLATFORMTHEME=qt6ct + style=Breeze，Kvantum 不生效，怎么测都测不出来）。
constexpr int kWindowShadowMargin = 14;

// 画无边框窗口的投影：把 cardRect 四周 margin 宽的那一圈涂上去，离卡片边缘 d
// 像素处的不透明度按**高斯**衰减(peak = shadowLgColor() 的 alpha，σ = margin/2.6)，
// 到 margin 处正好归零。为什么要高斯、以及逐层 source-over 的 alpha 怎么反解，
// 见 theme.cpp 里 paintWindowShadow() 的注释。
//
// **必须画在窗口自己的 paintEvent 里，不能用 QGraphicsDropShadowEffect。**
// 实测(2026-10-04，KDE Plasma 6.7 / Wayland / DPR=2)：effect 画的阴影**根本
// 不会出现在屏幕上**——离屏 QWidget::grab() 里有、真实合成里没有。于是窗口四周
// 那圈透明边距就裸露成"一圈壁纸"：GNOME 下壁纸颜色深、看不出来，KDE 默认壁纸是
// 亮的紫蓝渐变，看着就成了"窗口外面多了一条半透明边框"。用纯红阴影做过对照：
// effect 版在卡片周围一个红像素都没有，下面这个自绘版有 2 万多个。
//
// （Windows 上还有另一笔账：effect 的重绘范围会往 shell 外扩一个模糊半径，边距
// 为 0 时整个越界、UpdateLayeredWindowIndirect 直接失败，之前靠
// SessionWindow::syncWindowShadow() 在最大化时关掉 effect 绕过去。自绘阴影不
// 会越界，那套绕行也一并去掉了，见 docs/PORTING_WINDOWS.md。）
void paintWindowShadow(QPainter &painter, const QRect &cardRect, int margin);

// 绘制 Industry 设计系统里 .blueprint 卡片的招牌视觉——1px 发线边框 + 四角
// "+"形注册标记(对应 styles.css 的 .blueprint/.corner:11x11px 标记，中心在
// 矩形四角向外 -6px 处，由一条竖线(x=5)和一条横线(y=5)组成，颜色是
// text 55% 透明度)。SessionWindow 外框用它画出跟设计稿一致的边框；Phase 1
// 的卡片/对话框会复用同一个函数。rect 是要画边框的矩形本身(不含标记向外
// 探出的部分，调用方需要预留至少 6px 的外边距，否则标记会被裁掉)。
void paintBlueprintFrame(QPainter &painter, const QRect &rect);

// 只画 1px 发线边框、不带四角标记。
//
// **无边框窗口的边框必须画在 card 这一层**(见 app/blueprintframe.h)：画在
// card 自己的 paintEvent 里才行，画在顶层窗口(透明边距那一层)上的边框会被
// card 的不透明底整个盖掉——Qt 里父 widget 先画、子 widget 后画，而 card
// 恰好盖住了右/下两条边所在的像素，于是"右边缘和下边缘总是不出来"。
// tools/unit-tests/window_border.cpp 里有一条可重跑的复现(画在顶层的两种
// 写法分别只活下来 48 与 1 个像素)。
void paintHairlineBorder(QPainter &painter, const QRect &rect);

// 按钮的三种变体——对应新版 QSS(assets/qss/tatoterm-light.qss)里
// QPushButton[variant="..."] 那几条全局规则。这个函数不再自己拼 QSS，
// 只是设置 "variant" 动态属性再 polish 一下，让全局样式表接管，见
// theme.cpp 的实现注释。QLineEdit/QComboBox 不需要对应的 style×() 函数
// 了——新 QSS 对它们是无 objectName 限定的全局规则，创建后天然生效，
// 以前专门拼一份局部 QSS 的 styleLineEdit()/styleComboBox() 已删除。
enum class ButtonVariant { Primary, Secondary, Ghost };
void styleButton(QPushButton *button, ButtonVariant variant);

// 应用/托盘图标——正式品牌资产，从 assets/icons.qrc 里的多分辨率 PNG 组一份
// QIcon(16-256px，Qt 会按实际需要的尺寸自动挑最合适的那张，不需要在运行时
// 缩放)。源文件见 design/TatoTerm_Logo_icon/design/icons/(tatoterm.svg 是
// 权威源，assets/ 下这份是 build.sh 生成并挑出来提交到仓库的产物)。
QIcon appIcon();

// IBM Plex Mono / Barlow(Condensed) 是设计稿走 Google Fonts CDN 引入的——
// 桌面客户端不适合联网拉字体，这里给等宽/无衬线候选族做兜底，字重/观感
// 不完全一致，等打包阶段决定要不要随包分发这两款(OFL 协议，可以分发)字体
// 再替换成精确版本。
// 注册随包分发的字体（assets/fonts）。必须在任何 QFont/QSS 生效之前调一次，
// 否则 "Barlow Condensed" 这个族名还不存在，全都会退到候选族。
void registerBundledFonts();

// 界面整体字号统一加大的档位。设计稿这套字号是按 10/11/12/13/14/15px 排的
// (见 assets/qss/tatoterm-light.qss)，所以"加大一个字号"就是 +1。这一个常量
// 同时管住三条路：QSS 里的 font-size(applyZoomToFontSizes() 一次性替换)、
// monoFont()/headingFont() 的 pointSize、以及少数几处直接 setPointSize() 的
// 地方(标签页关闭按钮、远程画面报错文案)。**改回 0 就是设计稿原尺寸**，不用去
// 动 QSS 里那三十多处声明。
// 不适用：终端字体(设置页"终端"分页单独配，见 terminalfontsettings.h)——那是
// 用户按"终端里一行放多少列"自己挑的，跟着整体界面变大反而帮倒忙。
// 改动后需重启应用才生效：QSS 是启动时一次性生成的。
constexpr int kFontSizeStep = 1;

QFont monoFont(int pointSize = 9);
QFont headingFont(int pointSize = 11, int weight = QFont::DemiBold);
// 品牌字标(连接 tab 上的 TATOTERM)专用：**固定 Barlow Condensed**，不跟"界面字体"
// 设置、也不跟平台默认字体走——Windows 默认界面字体改成系统字体之后，字标仍要
// 保持设计稿的样子。字号规则跟 headingFont() 一样(kFontSizeStep + 缩放)。
QFont brandFont(int pointSize = 13, int weight = QFont::Bold);

// 用户没在"外观 · 界面字体 / 中文字体"里选过时的平台默认。
//   Linux   空字符串——不插入任何族，走 QSS/headingFont() 原有的 Barlow Condensed +
//           内置中文字体(未来荧黑)，即设计稿的样子。
//   Windows "Segoe UI" + "Microsoft YaHei UI"——内置那两款都是压缩体、笔画细，
//           DirectWrite 下画得比 Linux 淡，同字号还显得小；对比微软雅黑之后决定
//           Windows 默认跟系统字体走。内置中文字体仍接在回退链最后兜底。
// 设置页的两个字体下拉框拿它当"没选过时"的显示值。
QString platformDefaultUiFontFamily();
QString platformDefaultCjkFontFamily();

// 设置页"外观 · 界面字体"——只影响 headingFont()(UI 标题/品牌字重那一路，
// 见上面那个函数的注释)，不影响 monoFont()(终端字体是"终端"分页单独配的，
// 两码事)。空字符串(默认，未设置)= 用 headingFont() 原有的 Barlow 候选族
// 兜底；非空时插到候选族最前面优先匹配。跟缩放一样是"改动后需重启应用"，
// 不做实时生效，理由同 zoomPercent() 的注释。
void setUiHeadingFontFamily(const QString &family);
QString uiHeadingFontFamily();

// 设置页"外观 · 中文字体"。**拼在拉丁族后面**做按字符回退：拉丁字符用
// Barlow Condensed（或用户选的界面字体），中文用这一款。Qt 的字体族列表本来
// 就是按字符回退的，不需要另外做混排逻辑。
//
// 中文字体现在**随包分发**（未来荧黑 / Glow Sans SC 压缩体，8.9MB，见
// assets/fonts/README.md），所以这里的值空着也不会退到 Noto 去：走
// defaultCjkFontFamily()，即内置那一款。列出的仍然是本机已装的字体。
void setUiCjkFontFamily(const QString &family);
QString uiCjkFontFamily();

// 设置页"外观 · 字体"里的"文档字体"——**知识库里的文档正文共用**的字体：
// 编辑器的普通(预览)模式和源码模式，以及团队共享那一边的只读正文。改动之前
// 它们不是一个东西：普通模式跟着全局界面字体(QSS 里那条 QWidget 规则，Barlow
// Condensed)，源码模式写死等宽族，同一个文档切一下模式、或者换个入口看，就换
// 一副面孔。现在它们都走 QSS 里同一条声明(#EditorSource, #EditorPreview,
// #KbSharedBody)，由 applyDocumentFontOverride() 按用户选择改写。
// 用户没设过时就是源码模式原来那套候选族(QSS 里写的 "IBM Plex Mono",
// monospace——本机没装 IBM Plex Mono 就由 Qt 回退到系统等宽字体，也就是用户
// 看到的"系统默认字体")。
// 跟界面字体/中文字体一样是"改动后需重启应用"，理由也相同：改的是 QSS 里的
// font-family 声明，而全局样式表的字体声明优先级高于 QWidget::setFont()，
// 只给编辑控件设 QFont 会被样式表盖掉。
void setUiDocumentFontFamily(const QString &family);
QString uiDocumentFontFamily();

// 文档字体"当前真正生效的那一款"(用户没在设置里选过时用它)：即 QSS 里那条
// 候选族的首选 "IBM Plex Mono" 经 Qt 解析后实际命中的字体族。设置页的
// QFontComboBox 拿它当初始选中项——直接塞 "IBM Plex Mono" 的话，本机没装
// 这款字体时下拉框会显示成一个并不存在的族名。调用时需要已有 QGuiApplication。
QString defaultDocumentFontFamily();

// 内置中文字体（未来荧黑 / Glow Sans SC 压缩体）的资源路径。registerBundledFonts()
// 注册它，cjkfontnormalizer 直接从 qrc 读字节做宽度规范化。
inline constexpr const char *kCjkFontResource = ":/fonts/GlowSansSC-Compressed-Regular.otf";

// 默认的中文字体族名——用户没在"设置 · 外观 · 中文字体"里选时用它（内置那款）。
// 由 registerBundledFonts() 按"Qt 实际认出来的族名"填（不写死：这款字体的
// family(1) 是 "Glow Sans SC Compressed"、typographic family(16) 是
// "Glow Sans SC"，Qt 用后者）；注册失败时返回空，调用方那时不插入这个族，
// 退回 QSS 里写死的 "Noto Sans CJK SC"。
QString defaultCjkFontFamily();

// 应用最基础的全局配色。跟 applyStyleSheet() 配合：新版 QSS 主题系统落地
// 时(见那个函数)实测过，裸 QWidget 选择器上设 background/color 会顺着
// 控件树渗透进 QTermWidget 内部没有自己 objectName 的子 widget，导致
// 终端里没输出过内容的格子变成主题背景色(输出过的格子才是正确的黑底)——
// 这个项目已经踩过两次同一个坑。现在的解法是 assets/qss/tatoterm-*.qss
// 的裸 QWidget 规则只留 font-family/font-size，不设 background/color，
// 这两个默认值改回来交给这里的 QPalette 兜底(不会被 QSS 覆盖到的具体
// 容器，比如 TitleBar/GroupPanel，各自的 #objectName 规则显式声明了
// background，不受这条限制)。
void applyBasePalette(QApplication &app);

// 加载 assets/qss/tatoterm-{light,dark}.qss 并 setStyleSheet()，随系统
// 深浅色偏好变化重新拼装(见 style/colorschemewatcher.h，不是直接用
// QStyleHints::colorSchemeChanged)。跟 applyBasePalette() 配合使用，
// 不能只调这一个——见上面那个函数的注释。
void applyStyleSheet(QApplication &app);

// Windows：QSS 生成的字体会丢掉 hinting/抗锯齿设置，polish 后统一补回去。
// 必须在 applyStyleSheet() 之后调用一次；之后新建的控件由事件过滤器兜住。
void installFontRenderingFix(QApplication &app);

// 让 bg()/surface()/text() 这几个函数知道"现在是深色还是浅色"——跟
// applyBasePalette()/applyStyleSheet() 一样订阅同一个共享的
// ColorSchemeWatcher，变化时除了记下新状态，还会把应用内所有 widget
// 都 update() 一遍，逼自绘控件(TabItem 等)用新颜色重画一遍 paintEvent
// (它们不会自己知道这几个函数的返回值变了)。main.cpp 里跟另外两个
// apply* 一起调，三个都要调，缺一个深色模式都不完整。
void watchColorScheme(QApplication &app);

// 用户在设置页(外观 · 主题)里选的深浅色覆盖——"system"(跟随系统，默认)/
// "light"/"dark"。写入 QSettings 的 appearance/colorScheme 键，
// bg()/surface()/text() 优先用这个值，覆盖不存在("system")时才退回
// ColorSchemeWatcher 的系统实时值，见 theme.cpp 里 darkModeFlag() 相关实现。
// setColorSchemeOverride() 写完设置后，复用 ColorSchemeWatcher::darkChanged
// 这同一条"系统深浅色变了"的广播路径(watchColorScheme()/applyBasePalette()/
// applyStyleSheet() 都已经连了这个信号)手动触发一次，让调色板/样式表/所有
// 自绘控件立刻按新覆盖值重算，不需要重启，也不需要调用方自己另外实现一套
// 重绘逻辑。colorSchemeOverride() 给设置页初始化三选一单选态用。
void setColorSchemeOverride(const QString &mode);
QString colorSchemeOverride();

// 设置页"外观 · 缩放"(90/100/110/125，默认 100)——只缩放字体
// (monoFont()/headingFont() 的 pointSize + QSS 里的 font-size 声明)，跟深浅色
// 覆盖不是同一类：不做实时生效(设置页那一行的提示文案是"改动后需重启应用")，
// 所以不需要另外广播一个信号——下次启动时 QSettings 里的新值会被
// monoFont()/headingFont() 自然读到。zoomPercent() 只读缓存值，非法值/未
// 设置一律退回默认 100。("外观 · 信息密度"是同一轮做的另一半，实测缩放
// 幅度感知不到就整个撤掉了，见 kSpaceN() 的注释。)
void setZoomPercent(int percent);
int zoomPercent();

// 给"用 theme:: 颜色拼了一段一次性 setStyleSheet() 字符串"的控件用——
// 这类局部样式(跟 IconRail/GroupPanel 那种交给全局样式表 objectName 规则
// 的不是一回事)不会因为 app.setStyleSheet() 重新加载就自动更新，字符串
// 在第一次调用 apply() 时就已经拼死了。传一个"怎么重新设一遍样式"的
// lambda 进来，这个函数负责先跑一次、再在往后每次深浅色变化时重新跑一遍；
// lambda 通常直接捕获 widget 的 this 指针，跟 widget 的生命周期绑定靠
// connect() 的 context 参数(widget 本身)自动处理——widget 销毁后这个
// 连接自动失效，不用手动摘。
//
// 用法：把原来的
//   widget->setStyleSheet(QStringLiteral("...").arg(theme::xxx()));
// 包一层变成
//   theme::styleDynamic(widget, [widget]() {
//       widget->setStyleSheet(QStringLiteral("...").arg(theme::xxx()));
//   });
void styleDynamic(QWidget *widget, std::function<void()> apply);

} // namespace theme
