# i18n 工具（界面文字翻译）

给"把源码里的中文界面文字接进 Qt 翻译链路"这件事配的一套脚本。翻译本身放在
`translations/tatoterm_{en,zh_TW}.ts`（要提交），`.qm` 是构建产物（在 `build/` 里，
不提交）。整体设计见 `src/core/translator.h` 顶部：**源码里的字符串就是简体中文**，
所以 zh_CN 不需要翻译文件，只有繁体和英文两份 `.ts`。

## 一轮完整的做法（每批一个提交）

```bash
# 1. 试算：只打印"打算包哪些字符串"，不改文件
python3 tools/i18n/wrap_tr.py --dry-run src/app/foo.cpp src/app/bar.cpp

# 2. 应用（会打印被规则跳过的候选，逐个人工确认）
python3 tools/i18n/wrap_tr.py --apply   src/app/foo.cpp src/app/bar.cpp

# 3. 编译。没有 QObject 上下文的地方（匿名命名空间的自由函数、静态表）会报
#    "'tr' was not declared" —— 用 scope_tr.py 换成显式 context：
python3 tools/i18n/scope_tr.py src/app/foo.cpp FooPage
#    （别忘了 #include <QCoreApplication>；静态初始化期的全局常量要改成函数，
#      否则那一刻 QApplication/翻译器都还不存在）

# 4. 刷新 .ts（lupdate）——configure 那一步记得带代理（libvterm 走 FetchContent）
cmake --build build --target update_translations

# 5. 在 tools/i18n/dicts/ 下新建一个 NN-名字.py，写本批的 EN（逐条手写）
#    和 TW（只写要在 opencc 底稿之上覆盖的台湾用语），然后：
python3 tools/i18n/fill_all.py

# 6. 构建 + 抽查（lconvert 来自 qt6-l10n-tools，/usr/bin/lconvert 是 Qt5 的壳，
#    要用 /usr/lib/qt6/bin/lconvert）
cmake --build build -j8
/usr/lib/qt6/bin/lconvert -i build/tatoterm_en.qm -o /tmp/en.ts   # 抽查译文
```

想不开着窗口验证界面语言：用隔离的配置/数据目录跑，不动用户自己的设置：

```bash
mkdir -p /tmp/tt-check/TatoTerm && printf '[app]\nlanguage=en\n' > /tmp/tt-check/TatoTerm/TatoTerm.conf
XDG_CONFIG_HOME=/tmp/tt-check XDG_DATA_HOME=/tmp/tt-data ./build/tatoterm
# 启动日志（$XDG_DATA_HOME/TatoTerm/TatoTerm/log/tatoterm.log）里会有
# [translator] 界面语言: "en" ":/i18n/tatoterm_en.qm"
```

## 脚本

| 文件 | 作用 |
|---|---|
| `wrap_tr.py` | 批量把中文界面字面量包成 `tr()`。带 C++ 词法感知：跳过注释/字符字面量、日志宏、`QSettings`、`setObjectName`/`setProperty`/`setStyleSheet`、正则，以及含 `: / ; # { } \ < > \| =` 或 `\n` `\t` 的串（这个项目里用户可见的中文用的是全角标点，出现那些 ASCII 基本就是路径/QSS/键值/格式串）。宁可漏，漏掉的会列出来人工判断。 |
| `scope_tr.py` | 把某文件里的 `tr(…)` 换成 `QCoreApplication::translate("<Context>", …)`，给没有 `tr()` 上下文的地方（自由函数、静态动作表）用，context 取类名以便跟同类条目合并。 |
| `fill_all.py` | 按 `dicts/` + opencc 生成 `.ts` 译文。**默认只补未翻译的条目**（不覆盖人工校对），`--force` 才整份重建。 |
| `dicts/NN-*.py` | 每批一个纯数据文件：`EN`（逐条手写英文）、`TW`（opencc s2twp 底稿之上要覆盖的台湾用语）。新增一批直接放新文件进来，`fill_all.py` 按文件名顺序合并。同一个源文在不同界面含义不同时（动作 vs 状态、单复数、称呼……），键写成 `("Context", "源文")`，查词时优先带上下文的、再退回只看源文，例如消息中心的按钮 `接受` = Accept、审计日志的结果值 `接受` = Accepted。 |

## 几个已经踩过的坑（改脚本前先看这里）

* **`QStringLiteral("x")` 换成 `tr("x")` 时要连它自己的右括号一起吃掉**，否则会多出一个 `)`。第一版脚本就漏了这一步，一次性改坏了 4 个文件。
* **三目表达式里的字面量别硬包**：`QString::fromUtf8(cond ? ptr : "中文")` 里那一支本来是 `const char*`，包成 `tr(...)` 之后三目两边都成了 `QString`，外面再套 `QString::fromUtf8()` 就编不过（spiceclient 里踩过一次，7 处）。脚本现在会把三目分支上的字面量列进 skipped，人工改成 `cond ? QString::fromUtf8(ptr) : tr("中文")`。顺带支持直接吃掉多余的 `QString::fromUtf8("中文")` 包装。
* **拼接字面量要整段包成一个 `tr()`**：`QStringLiteral("a" tr("b"))`、`tr("a") tr("b")` 都不是合法 C++。脚本现在会自己认出相邻字面量、把整段当一条包（`tr("a" "b")`，编译器合并、lupdate 也当同一条源文），`QStringLiteral(\n    "a"\n    "b")` 这种换行写法也认。但**同一条拼接里混着表达式**（`QStringLiteral("a") "b"`）本身就不是合法 C++，得先合并成相邻字面量再跑脚本。
* **判定 `QStringLiteral(` 前缀时别忘了补回被吃掉的空白长度**：先 rstrip 再按固定长度回退，会从前缀中间开始删（踩过一次：`QStringLiteral(` 被删成 `QStringLitr(`，编译报一片莫名其妙的错）。
* **词典里的换行/制表写成转义**（`"…\n\n…"`、`"复制\t%1"`）：lupdate 在 `.ts` 里写的是**真实字符**，两边不一致会全部比对失败、`fill_all.py` 报"词典里缺 N 条英文"。`fill_all.py` 的 `_unescape()` 负责还原，写词典时照转义写就行。
* **`.ts` 里上下文名是子元素 `<name>`，不是属性**：`context.get("name")` 永远返回 `None`，带上下文的词条会全部退化。踩过一次（`接受` 在审计日志里被填成 `Accept`）。
* **同一个源文出现在多个上下文时要主动查一遍**：拿 `lconvert` 出来的 `.ts` 按源文分组一列就能看到（本项目有 60 条），逐条判断"动作 / 状态""单复数""称呼"这类语义差异，需要区分的就用上面那种带上下文的键。只改一处而漏掉另一处，表现是某个按钮/列头读起来别扭，不会报错。
* **`--force` 之前可以先用差异验证安全性**：`cp translations/*.ts /tmp/tsbak/` → `fill_all.py --force` → `diff`。差异只应该是"译文升级"（例如历史遗留的 `关闭→Off` 被纠正成 `Close`）和 `type="vanished"` 标记被去掉（陈旧条目，无害）。如果冒出别的东西，说明 .ts 里有词典之外的人工改动，用备份还原。
* **繁体必须逐条转换**：把一批源文按行喂给 opencc 再按行 zip 回来，多行文案（含真实换行）会把输出撑成多行，后面的条目整体错位。
* **词典文件不要 `import` 执行**：早期版本顶层带副作用（重写 .ts、打印报告），import 进来会误伤。`fill_all.py` 用 `ast` 只取字典字面量。
* **`settingswidgets.cpp` 那种 `QCoreApplication::translate("ctx", "中文")` 的两参形式**：`wrap_tr.py` 会跳过第二个参数（它前面是 `, ` 而不是 `translate(`），别手动再包一遍。
* 静态初始化期（全局常量）不能用 `tr()`/`translate()`——那时翻译器还没装，要改成运行时求值的函数。
* **有些串是有意不翻译的**，`wrap_tr.py --dry-run` 全仓跑完还剩的候选就属于这类：
  - `qInfo()/qWarning()/qDebug()` 日志（`[spiceclient]`、`[rdpworker]`、`[translator]`、`[tatoterm]` 开头的那些）；
  - `src/core/translator.cpp` 里三个语言**自称**（跟随系统 / 简体中文 / 繁體中文 / English，只有「跟随系统」跟着界面语言变）；
  - 自动启动的 `.desktop` 模板、`QSettings` 键、对象名、QSS、fontconfig/颜色名、正则、文件对话框的过滤器模式部分。
  跑完 `--dry-run` 时如果只剩这几类，说明这一轮扫干净了。
