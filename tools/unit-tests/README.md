# 单元测试（纯函数 / 纯界面，不需要服务端、不需要真机）

目前有三个：`rdp_desktop_size.cpp`、`settings_layout.cpp`、`settings_search.cpp`。

## `rdp_desktop_size.cpp` —— RDP 请求的桌面尺寸

`src/rdp/rdpdesktopsize.{h,cpp}` 决定"向服务端请求多大的桌面"，而这一项决定的
正是**远程桌面的文字看起来多大**。它是从 Rdpsession 里抽出来的纯函数，就是为了
能被这样直接测——因为"要不要乘 devicePixelRatio"这一步很容易搞反，搞反了不报错、
不崩，只在 HiDPI 笔记本上表现为"远程文字只有一半大"（用户实测反馈过：Win7 目标 +
本机 200% 缩放，分辨率太高、字看不清）。

```bash
tools/build_against_app.sh tools/unit-tests/rdp_desktop_size.cpp /tmp/rdp_desktop_size
/tmp/rdp_desktop_size
```

覆盖：1x 屏上两档一致、2x 屏上"跟随本机"不乘缩放比而"物理分辨率"乘、1.5x 要
四舍五入（截断会少一像素）、固定尺寸与屏幕无关、坏值（0x0 / 99999x99999 / 缺高度）
一律兜底 1280x800 而不是把坏数字发给服务端、拿不到屏幕不崩、取值不认识时退回
"文字大小正确"那一档。

## `settings_layout.cpp` —— 设置界面别把东西挤在一起

这个测试是给两个"看得见但编得过、也测不出来"的问题写的，建的是**真的
`SettingsDialog`**（八个分页全在里面），逐页测量：

### 第一轮：控件挤在一起 = 格子撞了，不是空间不够

远程桌面那一页新加「分辨率」之后，用户反馈"设置界面应该是空间不够，所以增加的
rdp->分辨率和其他的挤在一起"。

结论是**真正的原因不是空间不够，是格子撞了**：那一页用的是 `QGridLayout`，
第 4 行早就被"本地音频"勾选框占着（`4, 0, 1, 2`），而新加的「分辨率」标签和
下拉框也放在 `(4,0)` `(4,1)`。**QGridLayout 对同一格放两个控件不报任何错**，
它只是叠在一起画，渲染出来就是「分辨」和「音频」两个字重叠、下拉框盖住勾选框。

为此查两件事：

1. **同一格不能有两个控件**（`checkGridOverlaps`）。叠着不改变 `sizeHint()`，
   所以"尺寸检查"永远查不出来，必须单独遍历 `getItemPosition()` 统计格子占用。
   报错会连控件文字一起打出来，一眼能认出是哪两个。
2. **每个下拉框里每一段文字都放得下**。用样式算出的真实文字区
   （`QStyle::SC_ComboBoxEditField`，已经去掉边框/内边距/右边箭头）跟
   `QFontMetrics::horizontalAdvance()` 比。
   一开始这里写的是"控件宽 × 0.65"这种经验值，**它给出过假报**：`1280 × 800`
   被算成"需要 80px、只有 78px 可用"（于是把空格去掉了），而真实文字区是 94px，
   绰绰有余。去掉空格本身没坏事，但当时的理由不成立——现在改用量出来的值。

### 第二轮：这一页内容太多 = 正文区只有 621px

用户又反馈"设置界面还是拥挤，这一页的内容太多了"。量一下就清楚了——卡片
960×660 是设计稿定死的，减掉 38px 标题栏，正文区只有 **621px**，而各页的**最小**
高度是：

| 分页 | 最小高度 | 结果 |
|---|---|---|
| 通用 | 648 | 超出 27px |
| 外观 | 408 | 放得下 |
| 终端 | 479 | 放得下 |
| 远程桌面 | 720 | 超出 117px |
| 快捷键 | 194 | 放得下 |
| 账号与同步 | 616 | 放得下（只剩 5px） |
| 安全与密钥链 | 399 | 放得下 |
| 关于 | 454 | 放得下 |

`QStackedWidget` 对放不下的页面不报错，直接把页面压到 621，行距和说明文字全被
挤在一起——正是用户看到的样子。

**没选"把卡片加高"**：720 只是远程桌面这一页，而且设计稿定的是 660，再高在
768 行的笔记本上（去掉标题栏/任务栏只剩约 700）就装不下了。改成
`settingswidgets::wrapScrollablePage()` **每页各自套一层滚动区**：页面被撑到
`max(视口, 自身最小高度)`，所以放得下的页根本不出滚动条，只有真放不下才出。

对应新增的检查：**`checkPageNotSqueezed`**（内容超过正文区时必须真的有滚动条，
而且滚动条要可见、有宽度：只写 QSS 的 `handle` 不写 `width` 时滚动条是不画的）、
**`checkNoHorizontalScroll`**（横向不该出现滚动）。溢出的页面会多存一张
"滚到底部"的图，用来确认最后那一节没被裁一半。

### 跑法

```bash
# PNG 默认存到 /tmp/settings-page-*.png，可用 argv[1] 换目录；
# 溢出的页面额外存 settings-page-N-bottom.png
QT_QPA_PLATFORM=offscreen /tmp/settings_layout /tmp
```

**测试里必须加载真实样式表和字体**（`theme::registerBundledFonts()` +
`applyBasePalette()` + `applyStyleSheet()`）：标题栏高度、设置行的行高、字号全在
`assets/qss/*.qss` 里，不加载就量到 Qt 默认样式下的尺寸（正文区会是 629 而不是
621），跟应用里对不上。offscreen 平台会打一行
`This plugin does not support propagateSizeHints()`，无害，忽略即可。

## `settings_search.cpp` —— 设置搜索没被滚动容器挡住

搜索是**遍历分页里的控件**找文字的，而这一轮每个分页外面都套了一层滚动容器。
要是还照 `QStackedWidget::widget(i)` 拿"页面"，拿到的是 `QScrollArea`——它的
layout 里只有视口，推不出"这一页有哪些小节"，于是每条结果的标题都会丢掉
`RDP · ` 这种小节前缀。不报错、不崩，只是搜索结果变难读。

所以固定了几条断言：小节前缀还在（搜「RDP」的结果里有 `RDP · …`）、命中的
`pageIndex` 真的对应那一页（搜「字体」恰好命中外观/终端/远程桌面三页）、
命中的控件确实在它自己那一页的子树里、页名命中时给一条"整页"结果、不存在的词
返回空。

```bash
QT_QPA_PLATFORM=offscreen /tmp/settings_search
```

## 用哪个脚本编

`tools/build_against_app.sh`（**通用**，不是 assist 专属）：它复用
`build/CMakeFiles/tatoterm.dir/` 里 CMake 生成的编译/链接参数，只把 `main.cpp.o`
换成测试自己的 main——链接的是同一份目标代码，不存在"测试里编的是另一份源码"
这种假通过。前提是先跑过一次 `cmake --build build`。

需要真服务端的两套端到端测试在 `tools/assist-tests/`，跑法见那边的 README。

两个界面测试都要先编再用 `tools/build_against_app.sh` 链接，命令是同一套：

```bash
cmake --build build -j8
for t in settings_layout settings_search rdp_desktop_size; do
  bash tools/build_against_app.sh tools/unit-tests/$t.cpp /tmp/$t
done
QT_QPA_PLATFORM=offscreen /tmp/settings_layout /tmp
QT_QPA_PLATFORM=offscreen /tmp/settings_search
QT_QPA_PLATFORM=offscreen /tmp/rdp_desktop_size
```
