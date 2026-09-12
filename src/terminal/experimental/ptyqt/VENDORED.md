# 来源

从 https://github.com/kafeg/ptyqt 的 `core/` 目录里挑了几个文件直接拷进来(不是
FetchContent 整个仓库、也不是 `add_subdirectory` 它自己的 CMakeLists.txt)：

- `iptyprocess.h` / `ptyqt.h` / `ptyqt.cpp` / `unixptyprocess.h` / `unixptyprocess.cpp`

原因：这个仓库自己的顶层 `CMakeLists.txt` 硬编码 `find_package(Qt5Core REQUIRED)`(跟
这个原型用的 Qt6 直接冲突)，`core/CMakeLists.txt` 里还 `REQUIRED` 了 OpenSSL/BZip2/
ZLIB/PCRE2/double-conversion 这几个库——但实际读过上面这几个源文件的 `#include`，一个
都没真正用到，纯属跟 PTY 本身无关的构建脚本冗余(大概率是从作者别的项目复制粘贴留下的)。
直接拷源文件、用这个原型自己的 CMakeLists.txt 编译(Qt6，不带那些不相关的依赖)比硬啃
它原本的构建系统更省事，也更看得清实际依赖了什么。

`winptyprocess.*`/`conptyprocess.*`(Windows 后端)这一轮没拷——先在 Linux 上验证
`unixptyprocess` 这条路能不能跑通，能跑通了再回头挪 Windows 那两个文件。

MIT 协议，见同目录 `LICENSE`(从原仓库原样拷贝，版权归原作者 Vitaly Petrov)。

版本：拷贝自 2026-09 clone 到的 HEAD(仓库最后一次真实提交是 2022-04，之后没更新过，
见 `docs/ARCHITECTURE.md` 第 8 节里记的"停更"风险)。

# 本地修改

拷进来之后对这些文件做过的改动(共两处,其余文件原样未动):

- `startProcess()` 多了个 `workingDirectory` 参数(`iptyprocess.h`/`unixptyprocess.h`
  的签名同步改),`TermWidget::start()` 把它一路透传下来。上游在这一行写死
  `setWorkingDirectory(QCoreApplication::applicationDirPath())`,从 `.desktop`
  启动时 shell 的起始目录就成了程序所在目录(打包安装后是 `/usr/bin`),而不是
  用户家目录;现在空值退回家目录,调用方(本地终端)显式传 `QDir::homePath()`。

- `startProcess()` 里 `QSocketNotifier::activated` 那个 lambda 的读取逻辑。上游是
  阻塞模式 fd 上的 `do { ::read(master, buf, 1024) } while (读到的字节数 == 1024)`,
  可读数据长度正好落在 1024 整边界、且之后不再有新数据时,循环会多读一次并永久
  阻塞——这个槽跑在 GUI 主线程,后果是整个界面彻底没响应。改成一次 `activated`
  只读一次(QSocketNotifier 是电平触发的,还有剩余数据下一轮会再触发),并补上
  `len <= 0` 的处理:上游把 -1 直接传给 `QByteArray(const char *, qsizetype)`,
  会被当成"找 NUL 结尾的 C 字符串",把未初始化的栈内存当作 shell 输出。缘由和
  实测数据写在那段代码的注释里。

  专项复现/回归测试:`qtvt-poc/src/hang_test_main.cpp`(上游版本必然卡死,修复版
  必然跑完);吞吐对照基准:`qtvt-poc/src/bench_main.cpp`。

  往 Windows 挪 `conptyprocess.*` 时注意同样检查一遍它那份读循环有没有相同问题。
