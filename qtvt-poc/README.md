# qtvt-poc

验证性原型，独立于 tatoterm 主程序，不接入主 `CMakeLists.txt`。目的：先在
Linux 上验证"`ptyqt`(跨平台 PTY 抽象) + `libvterm`(VT100 解析) + 自己写的
Qt6 `QWidget` 渲染层"这条组合路线能不能真的跑通，作为未来 Windows/macOS
移植时"要不要放弃 QTermWidget、换一套自己拼的终端组件"这个决定的依据。
背景见 `docs/ARCHITECTURE.md` 第 8 节。

## 现状(2026-09)：核心管线已跑通，v1 功能集

实测验证过(不是"编译过就算"，是真的起了 `/bin/bash`、真的敲了键盘、真的
解析了输出)：

- ptyqt(只挑了 `unixptyprocess.cpp` 等几个源文件直接拷进
  `third_party/ptyqt/`，原因和做过的 Qt6 移植补丁见该目录下
  `VENDORED.md`)真的能起一个 `/bin/bash` 子进程接到 PTY 上。
- libvterm(`FetchContent` 拉 neovim 维护的 fork)真的能把 bash 的输出正确
  解析成屏幕状态(颜色、光标、宽字符全部验证过)。
- `TermWidget`(`src/termwidget.h/.cpp`)自己的 `QPainter` 渲染 + 键盘转发
  能正常工作：敲的命令真的送到了 bash、bash 的输出真的被正确渲染出来。
- 宽字符(CJK)渲染：第一版有 bug(libvterm 用 `(uint32_t)-1` 当"这一格是
  宽字符占位"的哨兵值，第一版没识别，画出来是乱码方块)，已定位根因并修
  复——见 `termwidget.cpp` 里 `isContinuationCell()` 的注释。

验证方式：`build/qtvt_poc_test`(`src/test_main.cpp`)用 `QTest` 合成按键敲一条
带唯一标记的命令，等输出出现后，一边把渲染结果截图保存(人工核对像素)，
一边程序化断言 `TermWidget::debugScreenText()`(屏幕内容的纯文本导出)里
确实包含这条命令的输出——两种证据都要有，不是"看起来能跑"就算数。

## 怎么跑

```bash
cd qtvt-poc
cmake -B build && cmake --build build -j$(nproc)

# 交互式跑一下(起 /bin/bash，可以真的在里面敲东西)
./build/qtvt_poc

# 自动化验证(离屏渲染也能跑，不需要真显示器；退出码 0 = 通过)
QT_QPA_PLATFORM=offscreen ./build/qtvt_poc_test
```

## v1 明确没做的(不是遗漏，是刻意先不做，等基本管线验证过再说)

- 滚动回看(scrollback)——libvterm 的 `sb_pushline`/`sb_popline` 回调这一版
  全部传 `nullptr`，没接。
- 鼠标：选区、复制粘贴、鼠标事件转发给终端里的程序(比如 vim 的鼠标模式)。
- 输入法(IME)——`inputMethodEvent()` 没实现，中文输入法这一版打不了字
  (显示中文没问题，输入中文不行)。
- Sixel/图片协议、超链接识别、alternate screen 之外的花活。
- Windows/macOS 后端——这一版只编了 ptyqt 的 `unixptyprocess`，Windows 需要
  再拷 `winptyprocess.*`/`conptyprocess.*` 过来(同样要过一遍 Qt6 移植，
  参考这一版在 Unix 后端上踩过的两个坑：缺 `#include <QThread>`、
  `QProcess::setupChildProcess()` 虚函数在 Qt 6.6 被废弃改用
  `setChildProcessModifier()`)。
- 跟 `ProcessProcess::startProcess()` 现在的签名只接受 `shellPath`(不接受
  单独的 args 列表，`third_party/ptyqt/unixptyprocess.cpp` 里硬编码
  `m_shellProcess.start(m_shellPath, QStringList())`)——spawn 类似
  `ssh -J ... -i ... host` 这种带参数的命令之前，需要先给这个方法加一个
  `args` 参数，这一版还没做，先只验证"能不能起一个无参数的 shell"这个
  最基本的场景。

## 下一步(建议顺序，不是必须照做)

1. 补 `args` 参数支持，验证能不能正确 spawn 带参数的命令(为最终塞 `ssh` 铺路)。
2. 补滚动回看(基本可用性刚需)。
3. 挪 Windows 后端(`winptyprocess.*`/`conptyprocess.*`)过来，在 Windows
   上重复这一版在 Linux 上做的同一套验证(交互式 + `qtvt_poc_test` 自动化
   断言都要过一遍)。
4. 到这一步都顺利，再考虑要不要真的拿这套东西去替换 tatoterm 主程序里的
   `QTermWidget`——那是一次涉及字体/配色/右键菜单/复制粘贴/快捷键转发全部
   重新对接的大改动，不是这一版验证完就自动该做的事，需要重新评估。
