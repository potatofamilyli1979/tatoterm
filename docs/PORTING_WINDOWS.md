# Windows 移植

Linux 先行、Windows 单独立项，见 `ARCHITECTURE.md` 第 1 节表格最后一行。这份文档记
Windows 这一侧的**工具链决定和依赖来源**，以及每个决定背后实测出来的依据——不重复
`ARCHITECTURE.md` 里已有的架构说明。

分支：Windows 侧和 Linux 侧现在都在 `main` 上开发。`windows-port` 是早期留下的别名
（停在 `67589c1`，相对 main 没有任何独有提交），不需要再单独更新它。

## 1. 工具链：MSVC 主工程 + SPICE 走 MinGW 预编译 DLL

`cmcc-spice-poc/README.md` 里那段"MSVC/MinGW 不一致绕不过去"的分析**前提已经不成立**，
不要再按它下结论。那段成立需要两个条件，现在一个都不满足：

- 「QtWebEngine 在 Windows 上只有 MSVC 版」——**tatoterm 根本没有用 WebEngine**
  （全项目 grep 零引用）。那是 cmcccloudpc 的约束，不是这个项目的。
- 「MinGW 是 MSVCRT」——现在用的 MSYS2 **ucrt64** 环境是 UCRT。

实测到的关键事实：

| 构建 | C 运行时 | C++ 运行时 |
|---|---|---|
| `D:/Qt/6.11.2/msvc2022_64` | **UCRT**（`api-ms-win-crt-*`） | MSVCP140 / VCRUNTIME140 |
| `D:/Qt/6.11.2/llvm-mingw_64` | **UCRT** | libc++ + libunwind（Clang，不是 GCC 的 libstdc++） |
| MSYS2 `ucrt64` 的 spice DLL | **UCRT** | 不涉及（纯 C 库） |

**三边的 C 运行时是同一个**。这就是"MSVC 主工程链 MinGW 构建的 spice-client-glib"
能成立的技术依据，不是碰运气。成立的另外两个前提：

1. spice-client-glib 是**纯 C 接口**，导出符号没有 C++ mangling；
2. 内存所有权不跨 DLL 边界——GObject 的对象由库自己 `g_object_unref` 释放，
   glib 分配的字符串用 `g_free`（还是回到那个 DLL 里）。

> **所以：别往这条缝里加 C++ 库。** 一旦某个从 MSYS2 取的库导出 C++ 符号，
> MSVC 的 MSVCP140 和 Clang 的 libc++ 立刻对不上，这套就塌了。

### 验证记录

写了个探针（用的 API 是从 `src/spice/` 实际调用里挑的代表：`spice_session_new`、
`spice_channel_connect`、`spice_display_channel_get_primary`、`spice_main_channel_*`、
`spice_inputs_channel_key_press`、`spice_usb_device_manager_get`，外加可变参数宏
`g_object_set/get` 和 `g_signal_connect`），三关全过：

- **编译**：MSVC 零错误零警告（前提是 `/utf-8`，见第 2 节）
- **链接**：`gendef` + `lib /def:` 生成导入库，零错误
- **运行**：退出码 0；`g_object_set` 写进去的属性用 `g_object_get` 跨 DLL 边界读得回来，
  `g_free` 释放 glib 分配的内存没有问题，`spice_usb_device_manager_get` 返回真实对象

### 备选路线与放弃理由

- **纯 MinGW**：glib 生态最顺，但后面要做的自动升级（UAC + 安装器 + 签名验签）、
  托盘、开机自启、Credential Manager 全都偏 MSVC；调试器只能用 gdb/lldb，没有 PDB；
  mingw-w64 的 `<windows.h>` 是逆向重写的，COM/WinRT 风格的新 API 常缺。
  为**一个**依赖迁整条工具链，代价和收益不对等。
- **纯 MSVC（SPICE 也自己用 Meson 编）**：vcpkg 有 glib 的 MSVC 版，理论可行，但
  spice-gtk 官方从不测 MSVC 构建，是"可能成、但没人走过"的路。

## 2. `/utf-8` 是必需的，不是可选优化

MSVC 默认按系统代码页读源文件（简中机器上是 936）。本项目的注释**和界面字符串**全是
简体中文，不加 `/utf-8` 有两层后果：

1. 注释里某个 UTF-8 字节跟行尾凑成一个合法 GBK 字符，**把下一行整个吞掉**。第一次编
   SPICE 探针就踩了：一条中文注释吃掉了后面的 `#include`，报出来的是"所有类型都未
   声明"，完全看不出跟编码有关。
2. 就算侥幸编过，中文字面量也被按 GBK 解释，界面全是乱码。

已经加在 `CMakeLists.txt` 顶部的 `if(MSVC)` 分支里，连同 `NOMINMAX`。

## 3. 依赖来源

| 依赖 | 来源 | 状态 |
|---|---|---|
| Qt 6.11.2 | `D:/Qt/6.11.2/msvc2022_64` | Widgets/Sql/Network/WebSockets/LinguistTools 齐 |
| OpenSSL 3.6.4 | vcpkg `x64-windows` | |
| libssh 0.12.0 | vcpkg | 项目要 ≥0.11，满足；只依赖 openssl |
| FreeRDP 3.31.0 | vcpkg `freerdp[client]` | 已接入。只依赖 cjson / openssl / zlib，**不依赖 qtbase**，没有默认 feature，不要带 `ffmpeg`（会拉一大串，网络不稳时容易卡）。本机装了 18 分钟 |
| fontconfig 2.17.1 | vcpkg | 可选依赖，缺了只是中文压缩体字体不做宽度规范化 |
| **spice-client-glib 0.42** | **MSYS2 `mingw-w64-ucrt-x86_64-spice-gtk`** | 见第 1 节 |
| **libvncclient 0.9.15** | **MSVC 从源码编客户端静态库** | vcpkg 没有这个 port。**不要用 MSYS2 的 `mingw-w64-ucrt-x86_64-libvncserver`**：它的 `rfbconfig.h` 按 MinGW 生成，打开了 `HAVE_SYS_TIME_H` / `HAVE_UNISTD_H` / `HAVE_LIBPTHREAD`，`rfbclient.h` 会 include MSVC 没有的 `sys/time.h`、`unistd.h`、`pthread.h`；这几个头又和 MinGW 的 `stdio.h`、`windows.h` 在同一个 `ucrt64/include` 根目录，整个目录加进 include 路径会让 MSVC 拿错系统头文件，还要随包带 gnutls 一长串 DLL。源码用 MSVC 编时这些开关由 `check_include_file()` 实测生成、自然关掉，线程走 Win32，加密/压缩复用 vcpkg 的 OpenSSL、zlib、libjpeg-turbo |
| **qtkeychain** | **要自建** | 见下面的坑 |
| libvterm | FetchContent，锁在具体提交 | 两个平台必须同一份代码 |

### 坑：不能用 vcpkg 的 `qtkeychain-qt6`

它的 `vcpkg.json` 依赖 **`qtbase` + `qttools`**——vcpkg 会从源码编一整套 Qt6
（几小时、几十 GB），而且那是**和 `D:/Qt` 无关的另一套 Qt**，两套混链必炸。

正确做法：拿 qtkeychain 源码对着本机这份 Qt 编一份，用
`-DQt6Keychain_DIR=<前缀>/lib/cmake/Qt6Keychain` 指过来。Windows 后端走 Credential
Manager，`src/core/credentialstore.cpp` 一行都不用改。

**这条规则对所有 vcpkg port 通用：凡是依赖 `qtbase` 的，一律不能用。**

### 导入库：MSYS2 的 `.dll.a` MSVC 不认

MSYS2 提供的是 GNU ar 格式的 `libxxx.dll.a`，`link.exe` 用不了。`cmake/WindowsImportLib.cmake`
在**配置期**用 `gendef` + `lib /def:` 从 DLL 现场生成 `.lib`。

不把生成好的 `.lib` 提交进版本库，是因为它和具体那份 DLL 一一对应：MSYS2 那边
`pacman -Syu` 升级过 spice-gtk 之后，仓库里的旧 `.lib` 会和新 DLL 对不上，症状是
链接期一切正常、运行时找不到符号。现场生成保证两者永远同源。

### 坑：基名要用 `NAME_WLE`，不能用 `NAME_WE`

`get_filename_component(... NAME_WE)` 从**第一个**点截断：`libspice-client-glib-2.0-8.dll` 会变成
`libspice-client-glib-2`，于是去找 `libspice-client-glib-2.def`，而 gendef 实际写出的是
`libspice-client-glib-2.0-8.def`，配置期报「gendef 处理失败」——gendef 本身退出码是 0、文件也生成了，
很容易误判成 gendef 的问题。`libglib-2.0-0` 和 `libgobject-2.0-0` 也会各自塌成 `-2` 结尾的名字。
`NAME_WLE`（只去掉最后一个扩展名）要 CMake 3.14，项目最低 3.16，满足。

## 4. 协议开关

`cmake/Dependencies.cmake` 里三个选项，默认全开（Linux 完整构建与移植前一致）：

```
-DTATOTERM_WITH_SPICE=OFF -DTATOTERM_WITH_VNC=OFF -DTATOTERM_WITH_RDP=OFF
```

做这个开关不是为了给用户裁功能，是移植期的工程需要：各协议依赖的获取进度不一样，
主程序 + 终端 + SSH 这条主线不该被它们卡住。耦合本来就浅——只有
`app/sessionwindow.cpp` 的会话工厂和设置页各一处。

关掉之后，连接管理器照常显示该协议的主机，点开时弹"这份构建没有编入 X 协议的支持"
（不是静默无反应——两个调用点都是 `if (view = createSessionForProfile(...))` 的写法，
返回 nullptr 会什么都不发生，那是最难排查的失败方式）。

## 5. 与 Linux 有实质差异的几处代码

| 位置 | 差异 |
|---|---|
| `style/colorschemewatcher.*` | Linux 查 xdg-desktop-portal（规避 qt6ct 接管 `QStyleHints` 的问题）；Windows 直接用 `QStyleHints::colorScheme()`——那个问题是 Linux 平台主题插件特有的，Windows 上 Qt 直接读注册表 `AppsUseLightTheme`。**公开接口两边一致**，`theme.cpp` 十几处调用不用改。用 `TATOTERM_HAVE_DBUS` 宏分支，宏跟着"CMake 里链没链 Qt6::DBus"这个构建决定走 |
| `terminal/experimental/ptyqt/` | Unix 用 `posix_openpt`，Windows 用 ConPTY。上游 ptyqt 的 ConPTY 后端有 10 处实打实的问题（子进程绕开伪控制台去继承父进程标准句柄、靠读管道 EOF 判断 shell 退出、读线程捕获悬垂栈引用、`readAll()` 不清空缓冲、忽略 `ReadFile` 返回值导致 100% CPU 空转、`kill()` 竞态、ANSI `CreateProcess` 且泄漏……），逐条记在 `ptyqt/VENDORED.md` |
| `terminal/experimental/termwidget.cpp` | "shell 退出了"的信号来源不同：Unix 是内部 `QProcess::finished`，ConPTY 没有 QProcess 参与，走 `QIODevice::readChannelFinished` |
| `terminal/experimental/termwidget.h` | include `<vterm.h>` 之前 `#undef small`。Windows SDK 的 `rpcndr.h` 有 `#define small char`，而 libvterm 的 `VTermScreenCellAttrs` 恰好有个位域叫 `small`，替换后变成 `unsigned int char : 1;`（C2632）。`windows.h` 是间接进来的：libssh 头 → `winsock2.h` → `windows.h` → `rpcndr.h`，任何先 include `ssh/sshworker.h` 再 include `termwidget.h` 的文件都会中招。vterm.h 全仓库只此一处 include、也没有代码读 `.small`，所以单点 undef 足够 |
| `style/cjkfontnormalizer.cpp` | 界面汉字（Barlow Condensed → Glow Sans SC 回退）在 DirectWrite 下被横向拉伸 1.59 倍，Linux 那套「只改 OS/2.usWidthClass」完全无效。独立探针逐项量过（墨迹宽度，高度恒为 37px）：只改 OS/2 → 148px；只删 name 表里的 `Compressed` → 148px；**两处都改 → 93px**；原版照旧注册 + 双改副本 → 93px（Qt 挑中副本，不依赖注册顺序）；GDI 字体引擎下原版本身就是 93px。结论：DirectWrite 同时从 OS/2 和名字推断窄体。修法是 Windows 上副本额外删掉 name 表里的 `Compressed`（族名/样式名/PostScript 名，按内容去重重排存储区，Mac 平台记录按字节无损处理），自检在 Windows 上加了「解析到的样式名不含 Compressed」一条——旧自检只看 OS/2，在 Windows 上会误报成功。Linux 行为不变。**未覆盖**：用户在设置里自选的中文字体，规范化靠 fontconfig 定位字体文件，Windows 上这条路径直接跳过 |
| `main.cpp` + `terminal/terminalfontsettings.cpp` | **文字「像字体平滑没开」**。Qt 的 DirectWrite 后端在默认 hinting 档下走全 hinting：竖边有 ClearType 彩边，但横笔、斜笔上下边缘完全没有抗锯齿，是一格一格的硬台阶。独立探针（200% 缩放）统计笔画边缘「不带颜色的灰色过渡像素」（只来自垂直方向抗锯齿）：Default / Vertical / Full 都是 0.1%，**只有 `PreferNoHinting` 是 13.6%**。注意 Qt 文档的对照表写 Vertical 和 NoHinting 在 DirectWrite 下效果相同，**与实测不符**，只能用 NoHinting。同一探针还排除了窗口结构：普通窗口、`QGraphicsDropShadowEffect` 子树、无边框 + `WA_TranslucentBackground`（SessionWindow 的结构）三种环境逐像素一致，不用动窗口。修法：Windows 上把应用字体设成 `PreferNoHinting`（QSS 和各处 `setFont()` 不碰 hinting，会继承）；tatoterm 实测同一段文字灰色过渡从 0.1% 升到 9.9% / 14.2%。连带改终端：`TermWidget` 用 `QFontMetrics(F)` 直接量字体定格宽，而 `QFontMetrics` 不继承应用字体的属性、`QPainter::setFont()` 却会继承，不处理就是「按全 hinting 量、按无 hinting 画」，所以 `settingsTerminalFont()` 显式复制应用字体的 hinting（Linux 上复制过来仍是默认档，行为不变）。改完之后实测：界面文字观感与其他 Windows 程序一致，终端（含中文输出）对齐正常 |
| `rdp/rdpview.cpp` | **键盘扫描码**。原代码是 `nativeScanCode() - 8` 再查 evdev 表，这是 X11 的规则（X11 keycode = 硬件扫描码 + 8）。Windows 上 Qt 的 `nativeScanCode()` 取的是 `WM_KEYDOWN` 的 lParam 扫描码位段（掩码 0x1FF），即 Set-1 扫描码 + 扩展位 0x100，跟 RDP 的 `KBDEXT=0x100` 编码逐位一致，直接用即可。照搬 `-8` 的话每个键都会错位（A=0x1E 会发成 0x16，也就是 U），而且编译期完全看不出来。Linux 分支逻辑逐条不变。实测：连真实 RDP 服务器，连接、证书确认、画面与键鼠输入均正常 |
| `rdp/rdpworker.cpp` | **音频后端**原来写死 `sys:pulse`，Windows 上改为 `sys:winmm`（vcpkg 的 freerdp 显式关掉了 pulse/alsa/oss；`freerdp-client3.dll` 里能找到 `audin_winmm_thread_func` 等符号）。照搬 pulse 不会让连接失败——通道加载失败在 `handlePreConnect()` 里只降级——但远程音频会静默失效。**驱动器重定向**的本地路径在 Windows 上转成反斜杠。RDP 连接本身实测正常；远程音频、麦克风、驱动器重定向尚未单独验证 |
| `vnc/vncview.*` | **键盘 keysym**。Linux 上 `nativeVirtualKey()` 在 XCB 下就是 X11 keysym，RFB 直接要这个；Windows 上它是 VK_* 虚拟键码，只有大写字母和数字碰巧数值相同，小写字母、回车（VK_RETURN=0x0D，XK_Return=0xFF0D）、退格、方向键全错，而且大写字母「看起来能用」，粗测容易漏掉。Windows 分支 `keysymForEventWindows()`：非打印键查表（共用表 + Menu/Pause/Print/NumLock/ScrollLock/AltGr）→ 可打印字符用 `text()`（大小写、Shift 符号、键盘布局由系统算好，keysym 在 0x20~0xFF 与 Latin-1 相等）→ Ctrl+字母时 `text()` 是控制字符，退回 `key()` 映射成**小写**字母 keysym（X11 上 Ctrl+C 发的也是 XK_c）。按下时按扫描码记住发出的 keysym，松开时原样再发同一个——否则「先松 Shift 再松 A」会松开一个没按过的 `a`，服务端认为 `A` 一直按着。**CapsLock 不转发**：`text()` 已经带上本地 CapsLock 的效果（开着时 D 键发 XK_D），再发 `XK_Caps_Lock` 切换远端锁定，大小写就算了两遍——服务端收到 XK_D 时自己的 Lock 也开着，为打出大写补一个假 Shift，Shift+Lock 抵消成小写，表现为 CapsLock 不生效。诊断日志实测：CapsLock 前后发出的 keysym 已在 0x64/0x44 间正确切换，远端却表现为 CapsLock 不生效；不转发后正常。大小写只由本地状态决定，与本机指示灯一致。Linux 分支现在同样不转发 CapsLock（XCB 的 `nativeVirtualKey()` 已应用本地 CapsLock，见第 6 节）。实测：字母大小写、Shift 组合、CapsLock 均正常 |
| `vnc/vncworker.cpp` | **画面花、透出下层程序**。`client->format` 定成 32bpp/depth 24 与 `QImage::Format_RGB32` 布局对齐后直接包成 QImage，但 libvncclient 解码只写 B、G、R，第 4 个字节是 0 或随机值，而 `Format_RGB32` 约定最高字节必须是 0xFF。Qt 往 ARGB 窗口缓冲上画 RGB32 时认定不透明、整块拷贝，这个字节就成了 alpha：Linux 窗口不透明，alpha 被忽略；Windows 主窗口是 `WA_TranslucentBackground` 分层窗口，alpha=0 真透明。修法：整帧拷贝后把每个像素的 alpha 补成 0xFF（两个平台都做，本来就是正确的 RGB32；开销与那次整帧拷贝同量级）。实测：连 `192.168.100.62:5901`，画面正常 |
| `app/sessionwindow.cpp` | **最大化后画面没铺满、按钮错位、新旧画面重叠**。布局本身是对的（临时日志确认：最大化后边距确实变 0，shell/卡片确实铺满），问题出在上屏：主窗口是 `WA_TranslucentBackground`，Windows 上 Qt 用 `UpdateLayeredWindowIndirect` 提交每一帧，而 `QGraphicsDropShadowEffect` 的重绘范围会在 shell 四周各扩出一个模糊半径（32）。边距为 0 时这一圈整个落在窗口外，脏区域越界，系统调用失败：`UpdateLayeredWindowIndirect failed ... size=(2880x1704), dirty=(3008x1832 -64, -64)`，整帧被丢掉，屏幕上留着旧画面，之后只有不越界的小块重绘能提交成功，于是新旧拼在一起。X11/Wayland 合成器会自己裁掉越界区域，所以 Linux 上没有这个问题。修法：新增 `syncWindowShadow()`，**仅 Windows**：最大化和全屏会话时关掉投影（铺满屏幕时阴影本就无处可画），退出时先 `activate()` 让 24px 边距立即生效再打开投影，并强制整窗重绘。普通状态下模糊半径（32）虽然也大于边距（24），但实测改窗口尺寸不会触发失败，所以阴影参数不改。验证：连续两次最大化/还原，日志无任何提交失败，截图铺满、无重叠；标题栏最大化按钮、RDP 全屏进出（含先最大化再全屏）实测均正常。**2026-10-04 后记**：阴影改成窗口自绘（`theme::paintWindowShadow()`，原因是 `QGraphicsDropShadowEffect` 在 KDE/Wayland 下画的阴影根本不会出现在屏幕上，见 `style/theme.h` 里那个函数的注释），绘制范围永远在窗口矩形内，这条越界问题从根上没有了，`syncWindowShadow()` 现在只剩一句 `update()`；上面那份"仅 Windows 关掉 effect"的绕行代码已删 |
| `core/proxydialer.*` | **SSH 走代理的 WinSock 实现**（原来 Windows 上直接返回「暂不支持」）。头文件加 `ProxySocket` 别名：Windows 上是 `qintptr`（`SOCKET` 是 64 位，存 `int` 会截断；`INVALID_SOCKET` 按有符号正好是 -1），Linux 上仍是 `int`。SOCKS5 / HTTP CONNECT 握手两个平台共用一份，平台差异收拢到 `errnoText` / `sendAll` / `recvExact` / `recvSome` / 超时设置 / `connectToProxyHost` / `closeSocket` 这几个函数里。Windows 侧与 POSIX 的实质差异：非阻塞 connect 失败时 `select` 报在**异常集**而不是可写集；不用 `WSAPoll`（较早的 Win10 上连接失败不报事件）；`SO_RCVTIMEO` 收 DWORD 毫秒而不是 `timeval`，超时报 `WSAETIMEDOUT`；解析用 `GetAddrInfoW`；错误描述用 `FormatMessageW`（`gai_strerror` 在 Windows 上非线程安全）；首次使用前 `WSAStartup`。验证：独立测试程序经本机 Clash 跑 8 个用例全部符合预期——SOCKS5/HTTP × 域名/IP 字面量都读到目标 SSH 欢迎串（IPv4 字节序正确），连未监听端口 2 秒内报「连接被拒绝」而非卡满超时。接入 tatoterm 后实测：SSH 经 Clash 分别走 SOCKS5 与 HTTP CONNECT 连远端服务器，均正常。两点说明：① Windows 上连接被拒绝要约 2 秒，是系统收到 RST 后重发两次 SYN 的行为，Linux 上是立刻返回；② Clash 在真正连上目标之前就回复成功，所以「目标不通」时的代理报错翻译没有被实际跑到，这种代理下用户看到的是 libssh 层的超时/断开。**POSIX 分支未在本机编译过**（结构有调整：返回类型、`closeSocket`、`recvSome`），合回 main 前需在 Linux 上编一次 |
| `vnc/vncrelay.*` | **VNC 走代理的 WinSock 实现**（原来 Windows 上直接返回「暂不支持」）。libvncclient 只肯连 `serverHost:serverPort`，所以代理靠本机回环中继（原因见头文件注释）。中继逻辑两个平台共用一份，平台差异收拢到 `nativeSocket` / `closeSocket` / `sendAll` / `recvSome` / `waitReadable` / `setListenAddressOption` / `socketErrorText` / `ensureWinsock` 这几个函数里，`relayLoop` 的监听句柄改成 `ProxySocket`。Windows 侧的实质差异：`poll` 换成 `select`；**监听口不能用 `SO_REUSEADDR`**——它在 Windows 上的语义是允许别的 socket 抢绑同一端口，本机任何进程都能借此劫持中继口，改用 `SO_EXCLUSIVEADDRUSE`；监听口在 `dialThroughProxy()` 之前创建，要自己保证 `WSAStartup`；`send` 不需要 `MSG_NOSIGNAL`。句柄继承不用额外处理：ConPTY 起 shell 时 `bInheritHandles=FALSE`。验证：独立测试程序直接编这份 `vncrelay.cpp`，经本机 Clash 连 `192.168.100.62:5901`——SOCKS5 与 HTTP CONNECT 都经中继读到 `RFB 003.008`；第二条连接被拒绝（只接受一条）；`stop()` 后 50ms 内断开；另经中继连一台 SSH 服务器，欢迎串完整；代理端口不通时 `lastError()` 报「连不上代理服务器」；等待连接阶段调 `stop()`，监听口在一轮内关闭。**POSIX 分支未在本机编译过**（内联的 `poll`/`close` 改成了平台层函数），合回 main 前需在 Linux 上编一次 |
| `spice/spiceview.cpp` | **键盘扫描码**，与 `rdp/rdpview.cpp` 同一个问题、同一个修法：原代码 `nativeScanCode() - 8` 再查 evdev 表是 X11 规则，Windows 上 `nativeScanCode() & 0x1FF` 就是 Set-1 扫描码 + 扩展位 0x100，正好是 `spice_inputs_channel_key_press()` 要的编码。抽成 `spiceScancodeForEvent()`，按下/松开共用，evdev 表只在非 Windows 下编译，Linux 逻辑不变。实测：连 Windows Server 虚拟机（QEMU/KVM SPICE），连接、密码、画面、键鼠正常 |
| `remotedisplay/remotedisplayview.h` + `spice/spicesession.cpp` + `rdp/rdpsession.cpp` | **悬浮工具条加「Ctrl+Alt+Del」按钮**（SPICE、RDP；VNC 没有这个语义，不加）。本机键盘上的 Ctrl+Alt+Del 在 Windows 上是系统安全序列，永远到不了应用，远端 Windows 锁屏只能靠 Ctrl+Alt+End 快捷键，工具条上没有入口。按钮走的是快捷键同一个 `sendCtrlAltDelete()`（新增公有的 `requestCtrlAltDelete()` 包一层），点击会把焦点抢到按钮上、进而释放键盘抓取，发完把焦点还给画面。**不是 Windows 特有**：两个平台共用的代码，Linux 版同样会有这个按钮。实测：SPICE 连 Windows Server 锁屏界面，点按钮可以解锁 |
| `CMakeLists.txt` | `WIN32_EXECUTABLE ON`。不加的话 tatoterm.exe 是控制台子系统：从资源管理器双击会多弹一个黑色控制台窗口，且进程自带控制台，正是 ConPTY 子进程绕开伪控制台的诱因之一。其它平台忽略该属性 |
| `core/localshell.*`（新增） | 本地终端启动哪个 shell。Linux 看 `$SHELL`、退回 `/bin/bash`；Windows 按 `pwsh` > Windows PowerShell > `%COMSPEC%` 探。**必须返回绝对路径**，ConPTY 会拒掉相对路径 |

## 6. 已知的 Windows 特有问题

- **SPICE 的 USB 重定向需要 UsbDk 驱动**（Linux 版没有这一条）。spice-gtk 启动时查 `UsbDk` 服务，查不到就打印
  `GSpice-WARNING: UsbDk driver is not installed`，USB 重定向不可用，其余功能不受影响。**注意「装了」和「装好了」
  不是一回事**：本机实测有 `C:\Program Files\UsbDk Runtime Library\UsbDkHelper.dll`，但 `sc query UsbDk` 报 1060
  （服务不存在）、`drivers\UsbDk.sys` 也不存在，spice-gtk 照样报未安装——驱动那一步没有真正完成（需要管理员权限
  重装 MSI，可能要重启）。
  **现在的做法**：`UsbDk_1.0.22_x64.msi`（Red Hat 签名，Apache-2.0）收在 `packaging/windows/thirdparty/`，
  开 SPICE 时由 `cmake/InstallWindows.cmake` 装到包里的 `usbdk/`；安装器把它做成默认不勾选的「可选组件 · UsbDk」，
  勾选后 `[Code]` 用 `ShellExec('runas', msiexec, '/i ... /qn /norestart')` 单独提权安装，失败只提示、不影响本体。
  不勾选时 MSI 仍然留在 `usbdk/`，用户以后可以手动补装。
- **分发要带 spice 那条 DLL 链**：从 `libspice-client-glib-2.0-8.dll` 起在 `ucrt64/bin` 里递归 `objdump -p` 求依赖闭包，
  实测 **46 个**（glib/gobject/gio/gmodule、pixman、opus、lz4、libjpeg-8、json-glib、soup-3、sasl2、cacard、phodav、
  usbredir、libusb、nss/nspr、gstreamer 6 个、libgcc_s/libwinpthread 等）。**其中 OpenSSL 两个不拷**：MSYS2 与 vcpkg
  的 `libcrypto-3-x64.dll` / `libssl-3-x64.dll` **同名**，只能留一份；两边实测都是 OpenSSL 3.6.4，且 spice 导入的
  78 个 OpenSSL 符号在 vcpkg 那份里全部存在，所以共用 vcpkg 的。以后两边版本分叉时要重新核对。其余 44 个拷进
  exe 目录后，从 `tatoterm.exe` 起的整棵依赖树（61 个模块）没有缺失。**不需要带 gtk3**——`libspice-client-glib`
  不依赖它，装 gtk3 只是因为 MSYS2 把 client-glib 和 GTK widget 打在同一个包里。
- **SPICE 音频（已接通）**：spice-gtk 的播放/录音走 GStreamer（`spice-gstaudio`，要 `autoaudiosink`/`autoaudiosrc`、
  `appsrc`/`appsink`、`audioconvert`、`audioresample`）。MSYS2 装了 `mingw-w64-ucrt-x86_64-gst-plugins-good` 之后
  `autodetect` 和 `directsound` 就位，`cmake/InstallWindows.cmake` 的 12 个插件（app、audioconvert、audioresample、
  autodetect、coreelements、directsound、jpeg、playback、typefindfunctions、videoconvertscale、volume、vpx）
  覆盖了播放和录音两条链路；`main.cpp` 把 `GST_PLUGIN_SYSTEM_PATH_1_0` 指到 exe 旁的 `gstreamer-1.0/`，
  `GST_REGISTRY_FORK=no`（包里不带 `gst-plugin-scanner.exe`，在进程内扫插件）。
  验证方式：把插件路径只指向随包目录跑 `gst-launch-1.0 audiotestsrc ! autoaudiosink`（退出码 0、设备正常打开）
  和 `autoaudiosrc ! audioconvert ! fakesink`（录音源能打开）。H.264 视频流还要 gst-plugins-bad + gst-libav
  （后者拉整套 ffmpeg），默认的 MJPEG 用不到，暂不考虑。
- **SPICE 动态分辨率要求客户机装 agent**：分辨率跟随（刚连上、改窗口大小、全屏）靠 `spice_main_channel_update_display()`
  + `send_monitor_config()`，服务端 agent 不在时 spice-gtk 静默丢弃请求，不报错。实测 Windows Server 客户机没装
  spice-guest-tools 时远端始终停在 1024x768；装上之后 agent 就绪即补发，远端依次切到 1280x698、全屏 1440x900。
  代码两个平台完全一样，发的是 widget **逻辑**尺寸（200% 缩放下 1280x698 而不是 2560x1396），与 RDP 默认的「逻辑尺寸」一致。
  「目录映射」同理需要客户机里的 spice-webdavd。
- **启动时 `GSpice-WARNING: SpiceSession:gl-scanout is only available on Unix`** 是 spice-gtk 自己在 Windows 上打印的，
  tatoterm 没有设这个属性，无害。
- **SSH 基本功能实测正常**（Ubuntu 24.04 / OpenSSH 9.6，密码认证）：首次连接弹主机指纹确认、终端输入输出与中文、
  窗口尺寸同步到远端（`stty size` 前后一致变化）、SFTP 面板浏览远端目录，均正常。
- **SFTP「跟随 cd」依赖远端上报工作目录，不是 Windows 问题**。唯一信息来源是远端 shell 发的 OSC 7 或 OSC 3008；
  bash 本身从不发 OSC 7，systemd 的 OSC 3008 上报脚本要 256+ 才有（Ubuntu 24.04 是 255，Debian 13 的 257 有）。
  不上报的服务器上按钮是禁用的，需要用户点按钮同意后启用「shell 集成」（往远端注入一行 `PROMPT_COMMAND`，
  默认关闭，见 `ssh/shellintegration.h`）。实测：在 Ubuntu 24.04 上启用 shell 集成后，Windows 版可以正常跟随。
  OSC 7 的解析用的是 `QUrl::path()` 而非 `toLocalFile()`，不会在 Windows 上被转成 UNC 路径。
- **SSH agent 在 Windows 上不可用**。libssh 只支持经 `SSH_AUTH_SOCK`（Unix socket）连 agent，`ssh.dll` 里没有命名管道、
  `openssh-ssh-agent` 或 Pageant 的任何痕迹；而 Windows 自带的 OpenSSH agent 走的正是命名管道。所以 Windows 上
  只能用私钥文件或密码认证，`ssh_userauth_publickey_auto()` 里的 agent 那一步不会拿到任何密钥。这是 libssh 的限制。
- **「SSH agent 转发」已在 Unix 平台接通**：交互式 SSH 会话在设置开启且本机有 `SSH_AUTH_SOCK` 时，
  `SshWorker` 会请求 `auth-agent-req@openssh.com`，并把服务器打开的 agent channel 桥接到本机 agent；连接前
  有风险提示，默认取消。Windows 仍受 libssh 只支持 Unix socket 的限制，无法提供该能力。
- **Linux 版 VNC 的 CapsLock 已按 Windows 同一策略修复**：XCB 的 `nativeVirtualKey()` 来自
  `xkb_state_key_get_one_sym()`，会应用本地 Caps Lock，因此发出的 keysym 已经带大小写；再发
  `XK_Caps_Lock` 会让远端重复切换，表现为 CapsLock 不生效。现在 Linux 分支也不转发该键，大小写只由
  本地状态决定，与本机键盘指示灯一致。
- **打包**：AppImage/deb 那套（`cmake/Install.cmake`）整份只对 Linux 成立，`CMakeLists.txt` 里按
  平台分开。Windows 侧已有**便携版 zip**（`cmake/InstallWindows.cmake` + `packaging/windows/package.ps1`，
  见第 8 节与 `packaging/windows/README.md`）和 **Inno Setup 安装器**（快捷方式、卸载项、可选桌面图标）。
  服务端已有 `windows-x86_64` + `exe` 平台，安装版客户端支持在线升级。2026-12-10 用户已在 Windows
  实机走通「应用内下载 → 关闭当前 app → 运行安装器」流程。
  **还没做**：Authenticode 代码签名（等证书）、WSL / Windows Terminal 集成。
  UsbDk 已做成安装器可选组件（默认不装，见第 6 节），SPICE 音频已随包（见第 6 节）。
- **RDP 连 SHA-1 自签证书的服务器会卡在 TLS**：Windows 上 FreeRDP 用的是 vcpkg 的
  OpenSSL 3，默认安全等级拒收 SHA-1 签名的证书——而 Windows 主机自签的 RDP 证书
  常常就是 RSA 2048 + `sha1RSA`（实测某云电脑跳板机）。报出来是
  `ERRCONNECT_TLS_CONNECT_FAILED`，连证书确认弹窗都走不到；mstsc 走 Schannel 不看
  这套，于是"同一台服务器自带客户端能连、tatoterm 连不上"。`rdp/rdpworker.cpp`
  里首次用 FreeRDP/OpenSSL 默认 TLS 等级连接；只有明确报
  `ERRCONNECT_TLS_CONNECT_FAILED` 时，销毁半初始化 context，用
  `TlsSecLevel=0` + `ALL:@SECLEVEL=0` 重新建一个再连一次。证书可不可信仍由程序
  自己的 TOFU 确认把关，不会所有连接一上来就降级。
- **RDP 的 NLA 认证需要 OpenSSL 的 legacy provider**：OpenSSL 3 把 MD4 挪进了 legacy
  provider，而 vcpkg 把它编成独立模块 `bin/legacy.dll`，不像 Linux 发行版装到系统目录。
  打包时放进 exe 旁的 `ossl-modules/`，`main.cpp` 启动时把 `OPENSSL_MODULES` 指过去；
  缺了它连只接受 NLA 的服务器会在认证阶段失败（WinPR 打印
  `OpenSSL LEGACY provider failed to load, no md4 support`）。

## 7. 本机环境的两个坑（跟移植本身无关，但会浪费时间）

- **网络不稳**。`github.com` / `repo.msys2.org` / `openssl.org` 会间歇性超时或 TLS
  握手失败，同一地址前后两次测结果能完全不同。**vcpkg 和 winget 都没有重试、超时又
  极长**，一次抖动就永久挂起（实测 vcpkg 下载自带 CMake 时 0 字节挂了 25 分钟）。
  对策：卡住就手工用 curl 把对应文件下到 `vcpkg/downloads/`（文件名和 SHA512 见
  `vcpkg/scripts/vcpkg-tools.json`），vcpkg 会直接用。MSYS2 的源已经换成 USTC。
- **别在 exFAT 盘上放仓库或构建目录**。外接盘是 exFAT：不支持符号链接和可执行位
  （拷贝会丢），簇大小 1 MB——`.git` 实际 22 MB 会占掉 2.4 GB，`server/.venv` 更是
  占到 9.4 GB。仓库现在在 `D:`（NTFS）。
- **改头文件后增量构建不会重编**（简中 VS 上的 `/showIncludes` 前缀）。CMake 探测这个
  前缀时把 cl 输出的 UTF-8 按系统代码页（936）解码，写进 `CMakeFiles/rules.ninja` 的
  是一串乱码 `msvc_deps_prefix = 娉ㄦ剰: 鍖呭惈鏂囦欢:`；ninja 拿它跟 cl 真正打印的
  UTF-8 前缀按字节比，永远对不上，于是 `.ninja_deps` 里每个对象都是 `#deps 0`——
  **改了 .h 也不触发重编，编出来的还是旧 exe**（实测：改 `src/core/serverurl.h` 后
  `cmake --build` 报 `ninja: no work to do`，exe 里仍是旧地址）。`chcp 65001`、
  `VSLANG=1033`、在 CMakeLists 里覆盖 `CMAKE_CXX_CL_SHOWINCLUDES_PREFIX` 都试过，
  都不改变 cl 的实际输出或已生成的规则。对策：**动过 .h 就全量重建**
  （`cmake --build build-win --clean-first`，或者删掉构建目录里的 `CMakeFiles`/`CMakeCache.txt`
  重配）；怀疑构建是旧的时用 `ninja -t deps CMakeFiles/tatoterm.dir/src/core/syncclient.cpp.obj`
  看一眼，`#deps 0` 就是没在跟踪头文件。

## 8. 构建与运行（本机实测跑通的步骤）

第一个里程碑（主程序 + 本地终端，三个协议全关）按下面的步骤实测跑通：能启动、自动开出
本地终端、PowerShell 正常出版权信息和提示符、能执行命令、中文输出正常、窗口尺寸同步给 ConPTY；
在终端里执行 `exit` 后会话正常结束，conhost 与 powershell 子进程全部退出。

**构建类型统一用 RelWithDebInfo**：qtkeychain 是 DLL，链的是 `Qt6Core.dll`(Release)；
tatoterm 要是按 Debug 编会链 `Qt6Cored.dll`，一个进程里出现两份 QtCore。

```
# 1. vcpkg 依赖（网络抖动卡住时见第 7 节的对策）
vcpkg install libssh:x64-windows openssl:x64-windows "freerdp[client]:x64-windows"

# 2. qtkeychain：对着本机 Qt 自己编（不能用 vcpkg 的 port，见第 3 节）
cmake -S qtkeychain-src -B qtkeychain-build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_PREFIX_PATH=D:/Qt/6.11.2/msvc2022_64 -DCMAKE_INSTALL_PREFIX=D:/dev/deps/qtkeychain \
      -DBUILD_WITH_QT6=ON -DBUILD_TRANSLATIONS=OFF -DBUILD_TEST_APPLICATION=OFF
cmake --build qtkeychain-build && cmake --install qtkeychain-build

# 3. tatoterm（在 vcvars64 环境里）
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      "-DCMAKE_PREFIX_PATH=D:/Qt/6.11.2/msvc2022_64;D:/dev/vcpkg/installed/x64-windows;D:/dev/deps/qtkeychain" \
      -DTATOTERM_WITH_SPICE=ON -DTATOTERM_WITH_VNC=ON -DTATOTERM_WITH_RDP=ON
cmake --build build-win
```

### 打包：cmake --install 产出便携目录

`powershell -ExecutionPolicy Bypass -File packaging\windows\package.ps1` 在 `build-win` 里增量编译，
`cmake --install` 到 `packaging/windows/stage/TatoTerm-<版本>-windows-x64/`，再打成
`packaging/windows/dist/` 下的 zip。**包里有哪些文件只由 `cmake/InstallWindows.cmake` 决定**：

- 程序本体 + exe 资源（`assets/windows/tatoterm.rc.in`：图标、版本信息。以前 exe 里没有图标资源）；
- app-local 的 MSVC 运行库（从编译器所在 VC 目录的 `Redist/MSVC/*/x64/Microsoft.VC*.CRT` 取；没用
  `InstallRequiredSystemLibraries`，CMake 3.30 不认识 VS 18 的工具集，找不到时会静默什么都不装）；
- Qt 插件按清单装、`translations/qtbase_zh_CN/zh_TW.qm`；开 SPICE 时 12 个 GStreamer 插件；
- 其余依赖 DLL 安装时用 `file(GET_RUNTIME_DEPENDENCIES)`（dumpbin 解析）现算闭包，搜索顺序
  Qt → vcpkg → qtkeychain → MSYS2，同名的 OpenSSL 因此取 vcpkg 那份；有解析不到的依赖直接失败。

实测（0.6.7）：安装目录 100 个文件 89.8 MB，zip 39.2 MB；安装目录里 96 个 exe/DLL 的导入表逐个核对，
只靠包内文件和 System32 就全部满足；把 PATH 精简到只剩 Windows 系统目录后从安装目录启动，176 个
已加载模块全部来自安装目录或 Windows 目录。跟开发用的 `build-win` 相比少了 `d3dcompiler_47.dll`、
`opengl32sw.dll`（windeployqt 默认带的软件 OpenGL，界面是纯 QWidget 用不到）和 `Qt6Pdf.dll`
（只给 qpdf 图片插件用，没装那个插件）。

`package.ps1` 必须保存成 **UTF-8 带 BOM**：Windows PowerShell 5.1 读无 BOM 的脚本按 GBK 解码，中文把
引号吃掉，第一次跑就是一串 `Unexpected token`。

### 开发目录的手工部署：windeployqt 的两个坑

下面是开发时往 `build-win` 里手工部署的记录（让构建目录里的 exe 能直接跑）。打包不走这条路。

1. **不能直接 `windeployqt tatoterm.exe`**。它按**文件名**判断：凡是 `qt6` 开头的 DLL 都当成
   Qt 自己的模块、去 Qt 的 `bin` 目录里找——`qt6keychain.dll` 正好撞上这个前缀，报
   "Unable to find dependent libraries of D:\Qt\...\qt6keychain.dll" 然后退出。
   绕法：不让它扫 exe，把 exe 实际导入的 Qt 模块 DLL 直接喂给它，`--dir` 指到构建目录：
   `windeployqt --release --no-compiler-runtime --dir build-win Qt6Widgets.dll Qt6Network.dll Qt6Sql.dll Qt6WebSockets.dll Qt6Svg.dll`
2. **这样喂进去的 DLL 本身不会被拷**，SQLite 驱动也不会跟着 Qt6Sql 进来。要手工补：
   `Qt6Widgets.dll`、`Qt6Sql.dll`、`Qt6WebSockets.dll`、`sqldrivers/qsqlite.dll`、
   `styles/qmodernwindowsstyle.dll`。`Qt6Svg.dll` 和 svg 插件不能省——资源里有 12 个 SVG 图标。

第三方 DLL 另外拷：vcpkg 的 `ssh.dll`、`libcrypto-3-x64.dll`、`libssl-3-x64.dll`，以及
`qt6keychain.dll`。开 RDP 时再加 `freerdp3.dll`、`freerdp-client3.dll`、`winpr3.dll`、`cjson.dll`、`z.dll`
（通道都静态编进了 `freerdp-client3.dll`，不需要单独的插件 DLL）。开 VNC 时再加 vcpkg 的 `jpeg62.dll`
（libvncclient 是静态库，zlib/OpenSSL 与上面共用）。VNC 需要先按下面的步骤编好 libvncclient，默认前缀
`D:/dev/deps/libvncserver`，别处用 `-DTATOTERM_LIBVNC_PREFIX=` 指定。

开 SPICE 时再加 MSYS2 `ucrt64/bin` 下 `libspice-client-glib-2.0-8.dll` 的依赖闭包（见第 6 节，44 个，OpenSSL 两个用
vcpkg 的不拷）。前提是 MSYS2 装了 `mingw-w64-ucrt-x86_64-spice-gtk` 和提供 `gendef` 的 `mingw-w64-ucrt-x86_64-tools-git`。

### libvncclient：MSVC 从源码编客户端静态库

```
vcpkg install libjpeg-turbo:x64-windows        # zlib、openssl 前面已经装过
git clone --depth 1 --branch LibVNCServer-0.9.15 https://github.com/LibVNC/libvncserver.git libvncserver-src

cmake -S libvncserver-src -B libvncserver-build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_PREFIX_PATH=D:/dev/vcpkg/installed/x64-windows \
      -DBUILD_SHARED_LIBS=OFF -DLIBVNCSERVER_INSTALL=OFF \
      -DWITH_ZLIB=ON -DWITH_JPEG=ON -DWITH_OPENSSL=ON -DWITH_THREADS=ON -DPREFER_WIN32THREADS=ON -DWITH_IPv6=ON \
      -DWITH_GNUTLS=OFF -DWITH_GCRYPT=OFF -DWITH_LZO=OFF -DWITH_PNG=OFF -DWITH_SDL=OFF -DWITH_GTK=OFF \
      -DWITH_LIBSSHTUNNEL=OFF -DWITH_QT=OFF -DWITH_FFMPEG=OFF -DWITH_SYSTEMD=OFF -DWITH_XCB=OFF \
      -DWITH_SASL=OFF -DWITH_WEBSOCKETS=OFF -DWITH_EXAMPLES=OFF -DWITH_TESTS=OFF -DWITH_TIGHTVNC_FILETRANSFER=OFF
cmake --build libvncserver-build --target vncclient
```

几个要点：

- **只编 `vncclient` 目标**。上游 `CMakeLists.txt` 里 `vncserver` 是无条件构建的，官方 install 规则也要求两个目标都在；
  服务端代码不需要，也不保证 MSVC 能编过，所以 `LIBVNCSERVER_INSTALL=OFF`，**手工安装**到 `D:/dev/deps/libvncserver`：
  `lib/vncclient.lib`，以及 `include/rfb/` 下 `keysym.h`、`threading.h`、`rfb.h`、`rfbclient.h`、`rfbproto.h`、`rfbregion.h`
  （来自源码树）和 `rfbconfig.h`（**在构建目录里生成**，不在源码树）。
- **静态库**（Windows 上 `BUILD_SHARED_LIBS` 默认就是 OFF）：直接链进 tatoterm，不用部署 DLL。代价是上游用普通变量而不是
  导入目标记录依赖，静态库本身不带依赖信息，zlib / jpeg / OpenSSL / ws2_32 由 `cmake/Dependencies.cmake` 补链；jpeg 和
  OpenSSL 链不链是读 `rfbconfig.h` 里的 `HAVE_LIBJPEG` / `HAVE_LIBSSL` 决定的，库编的时候带了什么就链什么。
- `WITH_TIGHTVNC_FILETRANSFER` 依赖 pthread，关掉；`WITH_LZO=OFF` 用自带的 miniLZO。
- 实测生成的 `rfbconfig.h`：`HAVE_SYS_TIME_H`、`HAVE_UNISTD_H`、`HAVE_LIBPTHREAD` 均未定义，`HAVE_WIN32THREADS`、
  `HAVE_LIBZ`、`HAVE_LIBJPEG`、`HAVE_LIBSSL` 均为 1。编译 76 条警告、零错误。
- 运行时 jpeg 是 vcpkg 的 `jpeg62.dll`，要随 exe 部署。

### FreeRDP 的 CMake 包名要按 config 文件名写

vcpkg 装出来的目录是 `share/freerdp`、`share/freerdp-client3`、`share/winpr3`，但里面的文件是
`FreeRDPConfig.cmake`、`FreeRDP-ClientConfig.cmake`、`WinPRConfig.cmake`。`find_package()` 找的是
`<名字>Config.cmake`，所以要写 `FreeRDP` / `FreeRDP-Client` / `WinPR`；按目录名写成 `freerdp-client3`
会直接报找不到包。导出的目标名是 `freerdp` / `freerdp-client` / `winpr`。

### 已观察到、尚未处理的现象

- **ConPTY 按 10×1 创建**：conhost 命令行是 `--width 10 --height 1`。`TermWidget` 构造时
  `recalcGrid()` 就跑了，那时 widget 还没布局，`qMax(1, …)` 算出一个极小网格。之后
  `resizeEvent` 会调 `m_pty->resize()` 纠正，实测 `dir` 的输出按整窗宽度排开，功能上没问题；
  更干净的做法仍然是等第一次真实布局之后再起 pty，避免 shell 启动的那一瞬间拿到一个 10×1 的尺寸。
- **左边距有残留的字形碎片**：部分行首字符左侧出现小点/笔画残影。尚未确认是否 Windows 特有
  （`paintEvent` 只重画 `event->rect()`，边距区域可能没被覆盖到）。
- **等宽标签里的汉字在 Windows 上回退成宋体**：两份 QSS 里 12 处 `font-family: "IBM Plex Mono", monospace;`
  后面都没有接中文字体（`applyFontFamilyOverride()` 只改写以 `"Barlow` 开头的声明），汉字只能交给系统回退。
  探针量过 Windows 的系统回退是宋体（衬线体）；Linux 上 fontconfig 的 `monospace` 一般解析到 Noto 系列
  无衬线中文。可见于连接管理器的「命中 0 / 0 台」和表头「名称 协议 地址 分组 状态」。跟横向拉伸无关，
  是否要在等宽链后面也接上内置中文字体、以及只在 Windows 上接还是两个平台都接，待定。
- **日志里有一条 `QFont::setPointSize: Point size <= 0 (-1)`**：每次启动约 10 秒后出现。已排除
  终端字体（`terminal/fontSize` 默认 11），出处未查。


## Authenticode 签名辅助

`packaging/windows/sign_authenticode.py` 只负责构造/执行 `signtool` 命令，
证书仍由 CA 签发（证书存储按 SHA1 指纹，或 PFX + 环境变量密码）：

```powershell
# 证书在 CurrentUser\My，按指纹选；签 tatoterm.exe 和 setup.exe
python packaging\windows\sign_authenticode.py --signtool signtool.exe `
  --sha1 <thumbprint> --timestamp http://timestamp.digicert.com `
  tatoterm.exe setup.exe

# PFX + 密码从环境变量读（避免进命令行历史）
$env:TATOTERM_PFX_PASSWORD = "..."
python packaging\windows\sign_authenticode.py --signtool signtool.exe `
  --pfx cert.pfx --password-env TATOTERM_PFX_PASSWORD setup.exe
```

签名顺序：**先 Authenticode，再 `sign-release.py sign`（Ed25519）**。代码签名
会改写 exe，先做 Ed25519 会导致 sha256 对不上。脚本的 `--dry-run` 在 Linux
上也能用来检查命令；纯命令构造有 `packaging/windows/tests/test_sign_authenticode.py`
覆盖。

## 发布前验收清单（Windows 实机）

当前仓库里已有 Inno Setup 安装器、在线升级/Ed25519 验签和便携版打包。
2026-12-10 用户已在 Windows 实机走通安装/升级流程：

1. [x] 干净 Windows 用 `setup.exe` 安装，开始菜单/桌面快捷方式、卸载项正常；
   覆盖升级后旧 DLL/插件不残留（`InstallDelete`）。
2. [x] 安装器升级：程序内检查更新 → 下载 → Ed25519 验签 → 关闭当前 app →
   运行安装包 → 重新打开，版本号更新。当前接受这个交互，不要求完全静默。
3. [ ] Authenticode：用 CA 证书 `signtool sign /fd SHA256 /tr <RFC3161>` 签
   `tatoterm.exe` 和 `setup.exe`，再跑 `sign-release.py sign`（顺序不能反）；
   SmartScreen/UAC 发布者名正确。**暂不做，等证书。**
4. [ ] 开机自启：设置里开启 → 注销/登录 → 托盘启动且不弹主窗口；卸载后
   `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 的 `TatoTerm`
   值被清理。
5. [ ] WSL / Windows Terminal 集成尚未实现（P2 范围里列为待做）。
6. [x] UsbDk 随包：安装器「可选组件 · UsbDk」默认不勾选；MSI 始终装到 `usbdk/`，
   勾选时 `msiexec /qn` 提权静默安装，失败不影响本体。
7. [x] Windows SPICE 音频：GStreamer 播放/录音插件随包，仅用随包插件即可出声；
   真实 SPICE 服务端听感待验收。
