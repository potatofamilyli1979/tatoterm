# 随包分发的字体

两款，都在 `fonts.qrc` 里（编进可执行文件的资源，不依赖系统装没装）：

| 文件 | 用途 | 许可 |
|---|---|---|
| `BarlowCondensed-{Regular,Medium,SemiBold,Bold}.ttf`（4 个字重，约 400KB） | 拉丁界面字体（设计稿指定） | SIL OFL 1.1，全文见 `OFL.txt` |
| `GlowSansSC-Compressed-Regular.otf`（8.9MB） | **中文字体**（未来荧黑压缩体 / Glow Sans SC Compressed） | SIL OFL 1.1，全文见 `OFL-GlowSans.txt` |

启动时由 `theme::registerBundledFonts()` 用 `QFontDatabase::addApplicationFont()`
注册；两份许可全文另外随安装包装到 `/usr/share/doc/tatoterm/`（见
`cmake/Install.cmake`）。

## 为什么要随包带

* **Barlow Condensed** 基本不会预装。不注册的话 `headingFont()` 和 QSS 里写的
  `"Barlow Condensed"` 全都匹配不上，一路退到候选族（Barlow → Arial Narrow →
  sans-serif），在多数机器上会落到一款完全不同观感的字体上，设计稿的字宽/字重
  关系就没了。
* **未来荧黑（Glow Sans SC）** 决定的是**整个界面的汉字观感**：中文在 QSS 里当
  回退族用（拉丁字符走 Barlow Condensed，汉字往后回退到它），而发行版同样基本不
  预装。以前它只能靠用户在"设置 · 外观 · 中文字体"里选**本机已装**的那款，等于
  同一份设计在不同机器上长得不一样、新装的机器上根本没这个选项。现在它是默认值，
  用户在设置里选别的照样能覆盖。

## 体积：不压缩，8.9MB 直接进二进制

可执行文件 8.1MB → 17.0MB。试过压缩，结论都是不值得：

* **zstd**：这个 Qt 构建的 rcc 里被关掉了（`rcc --help` 里有 `--no-zstd`），在
  `.qrc` 里写 `compress-algo="zstd"` 不生效（实测二进制没变小）。
* **zlib -9**：只能压到 83%（8.9MB → 7.4MB），而 rcc 默认 `threshold` 要求压到
  70% 以下才采用，写了等于没写；就算强行调高 threshold 采用，也只省 1.5MB，换来
  每次启动多一次解压。
* 只带一个 Regular 字重（UI 里的 Medium/SemiBold 粗体由 Qt 合成），其余字重不带。

启动实测：注册 + 宽度规范化一共约 64ms（读 8.9MB + 改两个字节 + 再注册一次），
一次性开销。

## 压缩中文字体必须同时做宽度规范化

这款字体是**压缩字形**（OS/2 `usWidthClass` = 2 = 62.5%）。Qt 拿它当**回退字体**
用时，会按「请求宽度 100% ÷ 字体自报 62.5%」做**合成横向拉伸**，汉字被撑宽约 1.6
倍——字形轮廓没换，只是 X 方向拉宽（实测"汉字宽"：单族 51px，放进 Barlow Condensed
后面当回退族 79px，1.55 倍）。

所以 `main.cpp` 里注册完字体紧跟一步 `theme::normalizeCjkFontWidth()`：把当前生效
的中文字体复制一份、只把 OS/2 表里 `usWidthClass` 改成 5(Normal)，再用
`addApplicationFontFromData()` 注册进本进程（**只在内存里改**，不改也不重发字体
文件本身；也不落缓存文件——以前会在缓存目录写一份 8MB 的副本，没必要）。漏了这
一步，所有机器上的汉字都会是拉宽的。回归测试：`tools/unit-tests/bundled_font.cpp`
（它先断言"规范化前确实是拉伸的"，再断言"规范化后宽度一致"，两边都钉住，免得哪天
规范化悄悄不生效还看不出来）。

Glow Sans 的 OFL 里**没有** Reserved Font Name 条款（允许改后分发），但改过的字体
不该当"原版"发出去，所以仍然只改内存。

## 终端里的中文不在这条链上

终端是等宽字体（`#TerminalHost { font-family: monospace }` + `theme::monoFont()`），
中文回退走 fontconfig 的系统默认。终端混排对字宽（cell 宽度）很敏感，不在这条
"界面字体"链上换字体。
