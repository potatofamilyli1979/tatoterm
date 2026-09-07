# Linux 打包

这轮只做 Linux(deb + AppImage)。Windows 安装包不在这轮范围内，完全跳过——
本目录及 `cmake/Install.cmake` 都不含任何 Windows 相关内容。

## 前提

`CMakeLists.txt` 需要在 `add_executable(tatoterm ...)` /
`target_link_libraries(tatoterm ...)` 之后加一行:

```cmake
include(cmake/Install.cmake)
```

这一行不属于本轮打包改动本身持久化的一部分(避免和并发编辑 `CMakeLists.txt`
的其他改动冲突)，由合并时手动加上。加上之后 `install()` 规则和 CPack(DEB)
配置才会生效。

## 构建 .deb

```sh
cmake -S . -B build
cmake --build build -j
cd build
cpack -G DEB
```

产出 `build/tatoterm_<version>_amd64.deb`(文件名由 `CPACK_DEBIAN_FILE_NAME
DEB-DEFAULT` 决定，自带架构后缀)。

用 `dpkg -c build/tatoterm_*.deb` 检查文件列表，`dpkg -I build/tatoterm_*.deb`
检查元数据(名称/版本/依赖)。

安装机器本身只需要标准的 `dpkg`/`apt` 即可安装产出的 .deb；构建打包这台机器
则只需要 `cmake`/`cpack`(`cpack` 是 CMake 自带的，装了 CMake 就有)。

## 构建 AppImage

```sh
./packaging/linux/build-appimage.sh
```

产出 `packaging/linux/dist/TatoTerm-<version>-x86_64.AppImage`。

脚本行为:
- 如果仓库根目录已经有 `build/`(即已经手动 `cmake --build build` 过)，
  直接复用；没有的话脚本自己做一次全新的 Release 配置 + 构建。
- 用 `cmake --install build --prefix packaging/linux/AppDir/usr` 生成
  `AppDir`——复用 `cmake/Install.cmake` 里的 `install()` 规则，不手工复制
  文件，保证"哪些文件进包"只有一份真相。
- 通过 `linuxdeploy` + `linuxdeploy-plugin-qt` 把 Qt6 运行时和其他非标准共享库
  (QTermWidget、FreeRDP3/WinPR3、spice-client-glib、libvncclient、qt6keychain)
  一起扫描打包进 AppDir，最后用 `appimagetool` 打成单文件 AppImage。
- 这三个工具(`linuxdeploy`/`linuxdeploy-plugin-qt`/`appimagetool`)优先用
  `PATH` 里已安装的版本；如果都没装，会自动从 GitHub Releases(continuous
  tag)下载对应的 AppImage 格式二进制到 `packaging/linux/.cache/`，下次运行
  直接复用缓存，不重复下载。

### 构建机需要的东西

- `cmake`、一个能跑的编译工具链(跟主项目构建要求一致)。
- `linuxdeploy`/`linuxdeploy-plugin-qt`/`appimagetool`——装了直接用 `PATH`
  里的；没装的话脚本会自动下载(需要联网；如果构建机完全离线，需要提前把这
  三个 AppImage 手动放进 `packaging/linux/.cache/`，文件名分别是
  `linuxdeploy-x86_64.AppImage`、`linuxdeploy-plugin-qt-x86_64.AppImage`、
  `appimagetool-x86_64.AppImage`)。
- `/dev/fuse` 可用(这几个工具本身是 AppImage，运行需要 FUSE；没有 FUSE 的
  容器环境可以给它们加 `--appimage-extract-and-run`，这次脚本没加，如果目标
  构建机没有 FUSE 需要相应调整)。
- `qmake6`(或 `qmake`，只要指向 Qt6)在 `PATH` 里，`linuxdeploy-plugin-qt`
  靠它定位 Qt 安装目录。

### 运行时依赖

打包进 AppImage 的库不需要目标机器预装(那正是 AppImage 的意义)。但少数
"必须由系统提供、不适合打包进沙盒"的底层库(比如显卡驱动相关的 OpenGL/EGL/
Vulkan 用户态驱动)仍然依赖目标机器自带，这是所有 AppImage 的通用限制，
不是 TatoTerm 特有的问题。
