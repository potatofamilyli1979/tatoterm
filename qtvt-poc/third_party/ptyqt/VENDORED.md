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
