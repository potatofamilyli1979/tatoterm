# 单元测试（纯函数 / 纯界面，不需要服务端、不需要真机）

目前有两个：`rdp_desktop_size.cpp`、`settings_layout.cpp`。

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

这个测试是为了一个"看得见但编得过、也测不出来"的问题写的：远程桌面那一页新加
了「分辨率」之后，用户反馈"设置界面应该是空间不够，所以增加的 rdp->分辨率和
其他的挤在一起"。

这里先说结论——**真正的原因不是空间不够，是格子撞了**：那一页用的是 `QGridLayout`，
第 4 行早就被"本地音频"勾选框占着（`4, 0, 1, 2`），而新加的「分辨率」标签和下拉框
也放在 `(4,0)` `(4,1)`。**QGridLayout 对同一格放两个控件不报任何错**，它只是叠在
一起画，渲染出来就是「分辨」和「音频」两个字重叠、下拉框盖住勾选框。改了半天标签
长短、说明文字换行都没用，因为病根不在这儿。

于是这个测试查三件事：

1. **同一格不能有两个控件**（`checkGridOverlaps`）。叠着不改变 `sizeHint()`，
   所以"尺寸检查"永远查不出来，必须单独遍历 `getItemPosition()` 统计格子占用。
   报错会连控件文字一起打出来，一眼能认出是哪两个。
2. **每个下拉框里每一段文字都放得下**。下拉框是固定 120px 宽（`kCompactComboWidth`），
   所以选项文字必须短；用 `QFontMetrics::horizontalAdvance()` 比对控件宽度。
   这一条真的拦下过东西：`1280 × 800`（带空格）需要 80px、可用只有 78px，
   去掉空格改成 `1280×800` 才过——肉眼完全看不出来。
3. **整页宽度不要超过对话框给的空间**，并且把渲染结果存成 PNG（默认
   `/tmp/settings-remote-desktop.png`），可以直接看图确认"不挤"。

```bash
# 默认把渲染结果存到 /tmp/settings-remote-desktop.png，也可用 argv[1] 指定路径
QT_QPA_PLATFORM=offscreen /tmp/settings_layout
```

阈值不追求精确：`kChromeRatio = 0.35` 是"下拉框右半边留给箭头和内边距"的经验值，
要抓的是"明显放不下"，不是差几像素的边界情况（真按各平台样式算指标反而更脆）。
offscreen 平台会打一行 `This plugin does not support propagateSizeHints()`，无害，
忽略即可。

## 用哪个脚本编

`tools/build_against_app.sh`（**通用**，不是 assist 专属）：它复用
`build/CMakeFiles/tatoterm.dir/` 里 CMake 生成的编译/链接参数，只把 `main.cpp.o`
换成测试自己的 main——链接的是同一份目标代码，不存在"测试里编的是另一份源码"
这种假通过。前提是先跑过一次 `cmake --build build`。

需要真服务端的两套端到端测试在 `tools/assist-tests/`，跑法见那边的 README。
