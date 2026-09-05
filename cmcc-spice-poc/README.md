# cmcc-spice-poc

最小可运行的 SPICE 协议 PoC:验证"Qt 直接链接 `spice-client-glib`(不经过
GTK/remote-viewer)"这条路线是否走得通。范围只到协议连接 + 键鼠转发,USB
重定向、显示(mpv 集成)、剪贴板、音频都还没做,是下一步。

已经在 Debian(Ubuntu 24.04 环境)里实际编译、并用假地址连接验证过整条链路
（GObject 信号 → GLib 主循环 → Qt 信号 → UI）是通的，日志能看到
`ERROR_CONNECT (Could not connect to ...: Connection refused)` 这种真实的
SPICE 层错误一路传到 UI，不是空跑。之后又拿真实 QEMU+SPICE 虚拟机测过一轮,
main/record/playback/usbredir 都顺利 OPENED,但 inputs 一直卡住不动——
下面这条踩坑记录值得看一眼。

### 踩坑记录:inputs channel 建了但不会自己连上

现象:`channel-new` 里能看到 `type=inputs`,但一直等不到它的
`channel-event ... OPENED`,`SPICE_DEBUG=1` 看下去发现它连
`spice_channel_constructed` 之后就再没动静,压根没进入 connect 流程。

去下了 Ubuntu 打的 `spice-gtk 0.42` 源码包直接看（不是猜的）,在
`src/spice-widget.c` 里找到答案:**SpiceSession 并不会自动帮你连所有
channel**。`spice_session_connect()` 只连 main channel;display / cursor /
inputs / smartcard 这几个 channel 是靠 GTK 的 `SpiceDisplay` 控件自己在
`channel-new` 回调里手动调用 `spice_channel_connect()` 连起来的——也就是说
这原本是 GTK 控件的活,不是 SpiceSession 内置行为。usbredir 是
`usb-device-manager.c` 自动连的,playback/record 是 `spice-audio.c` 自动连
的,所以这三类不受影响,唯独 inputs(以及我们没用到的 display/cursor)在
一个没有 `SpiceDisplay` 的纯 glib 程序里,永远等不到有人替它调用
`spice_channel_connect()`。

修法很直接:在 `spiceclient.cpp` 的 `onChannelNew()` 里,识别到
`SPICE_IS_INPUTS_CHANNEL(channel)` 之后自己补一行
`spice_channel_connect(channel)`。以后要接 USB 重定向/剪贴板等新 channel
类型,记得对照 spice-gtk 源码确认一下该类型是不是也需要这一步——不要想当然
以为所有 channel 都会自动连。

## 依赖(Debian/Ubuntu)

```bash
sudo apt install build-essential cmake pkg-config \
    libspice-client-glib-2.0-dev libglib2.0-dev \
    qtbase5-dev qt5-qmake qtbase5-dev-tools
```

版本对照:这台机器上装的是 `spice-client-glib 0.42`(soname 仍是 8,跟你
Windows 那份 `libspice-client-glib-2.0-8.dll` 是同一个 ABI 大版本),Qt 是
5.15.13。

## 用 Qt Creator 打开

直接 `文件 -> 打开文件或工程`,选这个目录下的 `CMakeLists.txt` 就行,不需要
`.pro` 文件。Qt Creator 现在对 CMake 工程支持很完整,配置 kit 的时候选本机
的 Desktop Qt 5.15 GCC 就可以。

命令行编译:

```bash
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Debug ..
make -j$(nproc)
```

## 怎么测试

你说本地已经有虚拟机了,给虚拟机的 SPICE 端口加两个建议参数,方便这版 PoC
验证鼠标(client/absolute 模式需要一个 tablet 设备)和最简单的免密测试:

```
-spice port=5930,disable-ticketing=on
-device usb-tablet
```

然后:

```bash
./cmcc_spice_poc --host <虚拟机IP> --port 5930
```

如果虚拟机配了密码票据,就用 `--password <ticket>`;要走 TLS 端口用
`--tls-port` 代替 `--port`。

连上之后窗口标题栏下面的状态栏会显示 `main channel 已连接` /
`inputs channel 就绪,可以发键鼠了`。点一下窗口拿到焦点,在虚拟机里选中一个
能看到光标/输入框的地方(比如登录框),鼠标移动、点击、打字母数字键应该都能
在虚拟机侧看到反应。

## 现在的已知限制(都是有意为之,不是漏掉了)

- **只发了基础扫描码(字母、数字、空格、回车、Tab、Esc、基本修饰键、F1~F12)**。
  方向键、小键盘、右 Ctrl/右 Alt、Home/End/Insert/Delete 这些在 PC/AT
  Set-1 里是 `0xE0` 前缀的扩展扫描码,`spice_inputs_channel_key_press()`
  内部具体怎么编码这个前缀我没有在没对照 spice-gtk 源码/没实机验证的情况下
  瞎猜,所以先跳过(`spiceview.cpp` 里会打印一条 warning)。下一步要做的话,
  去对照 spice-gtk `src/spice-widget.c`(或者新版本 `src/keycode/` 目录下的
  转换表)里发键消息那段代码抄过来,而不是自己猜格式。
- **没有 display / cursor channel**:故意的,你们画面走独立的 RTMP+mpv,不需要
  SPICE 自己的显示通道。
- **没有 USB 重定向**:`SpiceUsbDeviceManager` 不依赖 GTK,可以直接用,下一步
  在这个基础上加一个设备列表 + connect/disconnect_device_async 就行。
- **没有剪贴板/音频**:main channel 的 clipboard 信号、playback/record
  channel 都还没接,思路和 inputs channel 类似(订阅 channel-new、按类型转发)。
- **GLib 主循环桥接用的是 QTimer 轮询**(`spiceclient.cpp` 里 8ms 一次
  `g_main_context_iteration`),简单但不是最优;更"正确"的做法是把
  `GMainContext` 的 fd 通过 `QSocketNotifier` 接进 Qt 事件循环,避免轮询。
  当前这个量级下不影响可用性,先不做。

## 关于 Windows 移植

之前排查你 `cmcccloudpc` 那个运行时目录发现一个问题,值得先说一声:那个目录
里 `Qt5WebEngineCore.dll` 等一整套 Qt5 DLL 是 MSVC 编译的(QtWebEngine 在
Windows 上官方只出 MSVC 版本),但 `libspice-client-glib-2.0-8.dll` /
`libgtk-3-0.dll` 这些明显是 MinGW 编译的(`libgcc_s_seh-1.dll`、
`libwinpthread-1.dll` 这些是 MinGW 运行时的标志)。两套 C/C++ 运行时目前是
分开跑在两个独立进程里(cmccpice.exe 和 remote-viewer.exe)才没出事。

如果按这次 PoC 的方向把 spice-client-glib 直接链接进你的 Qt 主程序,这个
MSVC/MinGW 不一致就绕不过去了——要么把 spice-client-glib + glib + usbredir
+ libusb 这一整条链路也用 MSVC(通过 glib 的 Meson 构建系统是支持 MSVC 的,
但比沿用官方 MinGW 构建多一些工作量)重新编译一遍,要么整个工程(包括
QtWebEngine)都切到 MinGW 工具链。

这里有个可能更省事的选项,提前说一下留你判断:登录网页这部分如果换成
**WebView2**(调用系统自带的 Edge/Chromium 而不是自带一份 QtWebEngine),
就不再受"QtWebEngine 必须 MSVC"这个限制了,同时还能再省掉 Qt5WebEngineCore.dll
那 100MB。Qt 有 `QWebView`/原生 WebView2 的封装可以用,或者更轻量地直接用
微软的 WebView2 SDK 配合一个普通 `HWND` 嵌进 Qt 窗口里。这样一来,整个工程
(spice-client-glib + WebView2 + mpv)就都可以统一用 MinGW,跟 spice-gtk 官方
的 Windows 构建工具链保持一致,不用自己折腾 glib 的 MSVC 构建。这个改动不
影响这一版 PoC(Linux 上先跑通协议层),等要移植 Windows 的时候再决定。

## 下一步建议顺序

1. 补全扩展扫描码表(方向键等)—— 照抄 spice-gtk 的转换逻辑。
2. 接 `SpiceUsbDeviceManager`,做一个简单的设备列表 UI。
3. 用 libmpv 的 render API 把 RTMP 画面渲染到一个 `QOpenGLWidget` 里,跟这个
   `SpiceView` 拼到同一个窗口(这是解决"撕裂感"的关键一步)。
4. 剪贴板(main channel 的 clipboard 信号)、音频(playback/record channel)。
5. 决定 Windows 工具链方案(MinGW 全家桶 + WebView2,还是 MSVC 全家桶自建
   glib),再动手移植。
