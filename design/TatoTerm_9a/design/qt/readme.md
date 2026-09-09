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
| `TeamList` / `TeamTitle` / `TeamAvatar` / `TeamNotice` / `MemberTable` | 团队视图（列表宽 300、成员表、待处理申请条） |
| `MessageCard` / `MessageTitle` / `MessageMeta` / `RejectReason` | 消息中心 |
| `ScopeOption` / `Notice` | 共享对话框的三档范围卡片、灰底提示块 |
| `UpdateVersion` / `ReleaseNotes` / `UpdateBanner` | 升级窗口（更新说明只读） |
| `SettingsNav` / `SettingsPane` / `SettingsFooter` | 设置窗口 960×660，侧栏 194，底栏 44 |
| `SettingsRow` / `RowName` / `RowHint` | 设置条目行（44，密集分页 40） |
| `Switch` | 布尔开关 32×18，旋钮 14 |
| `ChoiceCard` / `Swatch` | 主题预览卡片、终端配色色块 |
| `ShortcutTable` / `ShortcutCapture` / `ConflictBar` | 快捷键页（录入态、冲突提示条） |
| `KeychainStatus` / `FingerprintTable` | 安全与密钥链页 |
| `AboutName` / `AboutTagline` / `AboutRow` | 关于页 |
| `SftpPanel` / `SftpToolbar` / `SftpCrumbs` / `SftpTree` / `SftpSize` / `SftpFooter` | SFTP 远程文件面板（默认宽 340，260–560 可拖） |
| `FollowCwd` | 「跟随 cd」三态按钮 |
| `SftpToggle` / `TransferProgress` | 状态栏里的「文件」开关与传输进度条 |
| `SftpDropOverlay` | 拖入上传时的整面板高亮 |
| `EditorTitle` / `EditorHint` / `EditorSource` / `EditorPreview` | markdown 编辑器 |

动态属性（`setProperty` 后需 `style()->polish(w)` 才生效）：

- `variant`：`primary` / `ghost` / `danger` —— QPushButton 的三种变体，默认（不设）即次要按钮。
- `tag`：`neutral` / `accent` / `outline` —— QLabel 当标签用。
- `mono` / `muted` / `accentText`：`true` —— QLabel 的字族与弱化色。
- `unread` / `handled`：`true` —— 消息卡片的未读底色与已处理弱化。
- `selected`：`true` —— 共享范围卡片、主题预览卡片、配色色块的选中边框（整块可点，不只点单选钮）。
- `dense` / `last` / `highlight`：`true` —— 设置条目行的紧凑高度、末行去发线、搜索命中高亮。
- `side`：`right` —— SFTP 面板换到终端右侧时，把分隔线从右边框挪到左边框。
- `current`：`true` —— 面包屑的末段（当前目录）。
- `state`：`detached` —— `FollowCwd` 的第三态「已偏离」（用户手动点开了别的目录，跟随暂时挂起）。checked 表示跟随中，两者都不设即关闭。

## QSS 做不到、需要代码画的部分

1. **蓝图角标**（`.blueprint` 的四个 `+`）—— QSS 无伪元素。用一个 `BlueprintFrame : QFrame` 在 `paintEvent` 里画 1px 边框 + 四角十字（臂长 6，线宽 1，颜色同 divider）。窗口、对话框、卡片都用它。
2. **图标栏角标**（待同步条数）—— 在 QToolButton 的 `paintEvent` 后叠画：右上角 14×14 accent 方块，居中 9px mono 数字，为 0 时不画。
3. **tab 的协议标记与状态点** —— 自绘 QTabBar 的 `paintEvent`：协议字母 10px mono 大写、字距 0.08em；状态点 5×5（已连接 accent 实心，重连中改画 10px「重连中」文字）。
4. **激活 tab 的顶部 2px accent 线** —— QSS 里已用 `border-top` 表达，但非激活 tab 也要占位 `border-top: 2px solid transparent`，否则选中时文字上下跳。
5. **终端选区与光标** —— 归 QTermWidget，走 `tatoterm.colorscheme`，不受 QSS 影响。
6. **表格列宽比例**（38% / 64 / 24% / 19% / 80）—— QHeaderView 的 resize mode，代码设。
7. **升级窗口的主按钮**—— 原地换文案与动作（升级 → 下载中… → 安装 → 安装中… → 重启应用），按钮位置与宽度不变，QSS 只提供 `variant="primary"` 与 disabled 态。
8. **布尔开关**（`Switch`）—— Qt 无原生开关，用 checkable `QAbstractButton` 自绘：32×18 轨道（开 accent，关 neutral-300），14×14 方形旋钮填窗口底色，内边距 2，方角不带动画或用 120ms 线性位移。不要用 QCheckBox 硬撑。
9. **设置条目行**（`SettingsRow`）—— QSS 给不了「最后一行无发线」，需代码在填充完该组后给末行 `setProperty("last", true)`。
10. **SFTP 面板与终端的分栏** —— QSplitter，SSH 会话专有；面板宽度、左右位置、跟随开关按连接记忆。切到本地终端或远程桌面 tab 时 `SftpToggle` 整个隐藏，不是禁用。
11. **文件树的「终端所在」标记** —— `SftpTree::item[cwd="true"]` 只在未选中时生效；行尾那枚 9.5px 的「终端所在」小标签要在 item delegate 里画，QSS 给不了。
12. **跟随 cd 的判定** —— 命令结束后读 `/proc/<pid>/cwd`（不解析 cd 命令），变化时滚动并展开到该目录，但不折叠用户已展开的其他节点。
13. **更新说明**—— 只读渲染 markdown，用 QTextBrowser（`setOpenExternalLinks(true)`、`setReadOnly(true)`），objectName `ReleaseNotes`；不要复用知识库的编辑器。

## 角标

三种，都要代码画（见上）：数字角标 14×14 accent 方块 + 9px mono（消息未读数、待同步数，为 0 不画）；方块角标 7×7（新版本可用）；小方块 5×5（未同步文档、消息未读、tab 状态点）。同一图标不同时出现数字与方块。

## 字体

Barlow Condensed（标题）、Barlow（正文）、IBM Plex Mono（等宽）。都不是系统自带，随程序打包并 `QFontDatabase::addApplicationFont`；中文回退在 QSS 里已写 `Noto Sans CJK SC`，Windows 上追加 `Microsoft YaHei`。

## 折叠断点

窗口宽 < 1120 收起详情面板（改为列表内展开），< 900 分组面板变浮层，最小窗口 960×600，中间列保底 520。在 `resizeEvent` 里切，不用 QSS。
