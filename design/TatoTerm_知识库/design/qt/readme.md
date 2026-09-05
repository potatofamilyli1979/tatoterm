# Qt 落地包

设计稿：`../../TatoTerm UI v2.dc.html`（6a 账号与知识库、3a 单窗口骨架）。
尺寸依据：`../TatoTerm 尺寸标注.dc.html`。交互依据：`../TatoTerm 交互规格.dc.html`。

| 文件 | 用途 |
| --- | --- |
| `tokens.h` | 颜色、间距、结构尺寸、字号的唯一来源（C++ 常量） |
| `tatoterm-light.qss` | 浅色主题，含全部尺寸声明 |
| `tatoterm-dark.qss` | 深色主题，只覆盖颜色，需在 light 之后加载 |
| `tatoterm.colorscheme` | QTermWidget 终端配色 |
| `../icons/` | 应用图标与 `build.sh`（.ico / hicolor PNG） |

## 加载

```cpp
QString qss = readAll(":/qss/tatoterm-light.qss");
if (isDarkTheme())                                  // QStyleHints::colorScheme() (Qt 6.5+)
    qss += readAll(":/qss/tatoterm-dark.qss");
qApp->setStyleSheet(qss);
```

跟随系统深浅：连 `QGuiApplication::styleHints()->colorSchemeChanged`，重新拼接并 `setStyleSheet`。
Windows 上先 `QApplication::setStyle("Fusion")`，否则原生样式会吃掉部分 QSS。

## objectName 映射

QSS 靠 objectName 选中，所以这些名字是接口的一部分，不要随手改：

| objectName | 部件 |
| --- | --- |
| `TitleBar` / `TitleBarLabel` / `WindowButton` / `WindowButtonClose` | 自绘标题栏（高 40，tab 条并入其中） |
| `ConnectionsTab` | 最左固定的「连接」tab |
| `IconRail` | 图标栏（宽 54，按钮 38×38，图标 17） |
| `GroupPanel` / `SectionHeading` | 分组（连接）或分类（知识库）面板，宽 236 |
| `HostTable` | 主机表（行高 30，表头 26） |
| `DetailPanel` / `Kicker` / `DetailTitle` | 右侧详情面板，宽 266 |
| `StatusBar` / `StatusPrimary` | 状态栏（高 28，IBM Plex Mono 11） |
| `Segmented` | 分段控件容器（内放 checkable QToolButton） |
| `FieldLabel` | 表单字段标签（mono 11，字距 1px） |
| `TerminalHost` | QTermWidget 的容器 |
| `RemoteHost` / `RemoteToolbar` / `RemoteToolbarTitle` | 远程桌面画面与悬浮工具条（高 40，距顶 16） |
| `DocList` | 知识库文档列表，宽 268 |
| `EditorTitle` / `EditorHint` / `EditorSource` / `EditorPreview` | markdown 编辑器 |

动态属性（`setProperty` 后需 `style()->polish(w)` 才生效）：

- `variant`：`primary` / `ghost` / `danger` —— QPushButton 的三种变体，默认（不设）即次要按钮。
- `tag`：`neutral` / `accent` / `outline` —— QLabel 当标签用。
- `mono` / `muted` / `accentText`：`true` —— QLabel 的字族与弱化色。

## QSS 做不到、需要代码画的部分

1. **蓝图角标**（`.blueprint` 的四个 `+`）—— QSS 无伪元素。用一个 `BlueprintFrame : QFrame` 在 `paintEvent` 里画 1px 边框 + 四角十字（臂长 6，线宽 1，颜色同 divider）。窗口、对话框、卡片都用它。
2. **图标栏角标**（待同步条数）—— 在 QToolButton 的 `paintEvent` 后叠画：右上角 14×14 accent 方块，居中 9px mono 数字，为 0 时不画。
3. **tab 的协议标记与状态点** —— 自绘 QTabBar 的 `paintEvent`：协议字母 10px mono 大写、字距 0.08em；状态点 5×5（已连接 accent 实心，重连中改画 10px「重连中」文字）。
4. **激活 tab 的顶部 2px accent 线** —— QSS 里已用 `border-top` 表达，但非激活 tab 也要占位 `border-top: 2px solid transparent`，否则选中时文字上下跳。
5. **终端选区与光标** —— 归 QTermWidget，走 `tatoterm.colorscheme`，不受 QSS 影响。
6. **表格列宽比例**（38% / 64 / 24% / 19% / 80）—— QHeaderView 的 resize mode，代码设。

## 字体

Barlow Condensed（标题）、Barlow（正文）、IBM Plex Mono（等宽）。都不是系统自带，随程序打包并 `QFontDatabase::addApplicationFont`；中文回退在 QSS 里已写 `Noto Sans CJK SC`，Windows 上追加 `Microsoft YaHei`。

## 折叠断点

窗口宽 < 1120 收起详情面板（改为列表内展开），< 900 分组面板变浮层，最小窗口 960×600，中间列保底 520。在 `resizeEvent` 里切，不用 QSS。
