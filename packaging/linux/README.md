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

## 构建 .deb（发布用：只出 Debian 13 的包）

```sh
packaging/linux/build-deb13.sh
```

产出 `packaging/linux/dist/tatoterm_<version>_amd64.deb` 和同名 `.sig` 签名。
自测时不想动签名私钥，用 `SKIP_SIGN=1 packaging/linux/build-deb13.sh`。

脚本在 `debian:13` 容器里编译、打包（构建环境见 `packaging/linux/deb13/Dockerfile`，
依赖全部是 Debian 13 仓库自带的版本），最后回到宿主机上签名。需要本机装好 Docker。

**为什么不在开发机上直接 `cpack`**：开发机是 Debian sid，编出来的程序要求
glibc 2.42 / Qt 6.10 的符号版本，装到 Debian 13（glibc 2.41 / Qt 6.8）上启动不了，
deb 的依赖写得再低也没用。Debian 13 上打的包在更新的系统上一般也能用，所以发布
只出这一种。本机 `cmake --build build && cd build && cpack -G DEB` 仍然能打包，
但只适合在本机自己装。

**依赖怎么来的**：`Depends` 由 `dpkg-shlibdeps` 按程序实际链接的库自动生成，
版本下限取打包那台机器上的库版本；只有运行时按名字加载的插件是手写的
（`libqt6sql6-sqlite`，以及推荐安装的 `libqt6waylandclient6`），见
`cmake/Install.cmake`。检查元数据：`dpkg-deb -f <deb> Depends Recommends`。

## 构建 AppImage

```sh
./packaging/linux/build-appimage.sh

```
产出 `packaging/linux/dist/TatoTerm-<version>-x86_64.AppImage`。

注意：这个脚本在当前机器上构建，AppImage 里的程序同样要求构建机的 glibc 版本。
在开发机（sid）上打出来的 AppImage 在 Debian 13 这类较老的系统上启动不了。


脚本行为:

- 如果仓库根目录已经有 `build/`(即已经手动 `cmake --build build` 过)，直接复用；没有的话脚本自己做一次全新的 Release 配置 + 构建。
- 用 `cmake --install build --prefix packaging/linux/AppDir/usr` 生成`AppDir`——复用 `cmake/Install.cmake` 里的 `install()` 规则，不手工复制文件，保证"哪些文件进包"只有一份真相。
- 通过 `linuxdeploy` + `linuxdeploy-plugin-qt` 把 Qt6 运行时和其他非标准共享库(QTermWidget、FreeRDP3/WinPR3、spice-client-glib、libvncclient、qt6keychain)一起扫描打包进 AppDir，最后用 `appimagetool` 打成单文件 AppImage。
- 这三个工具(`linuxdeploy`/`linuxdeploy-plugin-qt`/`appimagetool`)优先用`PATH` 里已安装的版本；如果都没装，会自动从 GitHub Releases(continuoustag)下载对应的 AppImage 格式二进制到 `packaging/linux/.cache/`，下次运行直接复用缓存，不重复下载。

### 构建机需要的东西
- `cmake`、一个能跑的编译工具链(跟主项目构建要求一致)。
- `linuxdeploy`/`linuxdeploy-plugin-qt`/`appimagetool`——装了直接用 `PATH`里的；没装的话脚本会自动下载(需要联网；如果构建机完全离线，需要提前把这三个 AppImage 手动放进 `packaging/linux/.cache/`，文件名分别是`linuxdeploy-x86_64.AppImage`、`linuxdeploy-plugin-qt-x86_64.AppImage`、`appimagetool-x86_64.AppImage`)。
- `/dev/fuse` 可用(这几个工具本身是 AppImage，运行需要 FUSE；没有 FUSE 的容器环境可以给它们加 `--appimage-extract-and-run`，这次脚本没加，如果目标构建机没有 FUSE 需要相应调整)。
- `qmake6`(或 `qmake`，只要指向 Qt6)在 `PATH` 里，`linuxdeploy-plugin-qt`靠它定位 Qt 安装目录。

### 运行时依赖
打包进 AppImage 的库不需要目标机器预装(那正是 AppImage 的意义)。但少数

"必须由系统提供、不适合打包进沙盒"的底层库(比如显卡驱动相关的 OpenGL/EGL/

Vulkan 用户态驱动)仍然依赖目标机器自带，这是所有 AppImage 的通用限制，

不是 TatoTerm 特有的问题。

## 发布升级包
客户端的"检查更新 / 自动安装"靠服务端的 releases 后台（见

`docs/SERVER_ARCHITECTURE.md` 5.1 节）。安装包必须带 **Ed25519 签名**，客户端

下载后用内置公钥验签，不过就拒绝安装。

**第一次（只做一次）**：生成密钥对。

```bash
python3 packaging/release/sign-release.py genkey

```
私钥写到 `~/.config/tatoterm-release/signing.key`（权限 600）。**妥善备份，**

**永远不要上传到服务器、不要提交进仓库**——换私钥意味着所有内置了旧公钥的客户端

都没法再自动升级。打印出来的**公钥**要放两个地方：

- 服务器 `server/.env`：`RELEASE_SIGNING_PUBLIC_KEY=<公钥>`
- 构建客户端时：`cmake -DTATOTERM_RELEASE_PUBKEY=<公钥> ...`
没带公钥构建出来的客户端能检查更新，但**不会**在程序内安装，只给"用浏览器

下载"——没法验证来源的可执行文件不装。

**每次发布**：

1. 改 `CMakeLists.txt` 里 `project(tatoterm VERSION x.y.z ...)` 的版本号。
2. 跑 `packaging/linux/build-deb13.sh`：在 Debian 13 容器里带公钥构建、打包，并自动签名（见上面"构建 .deb"一节）。
3. deb 已由脚本签好名；另外手动打的包（比如 AppImage）照下面签（版本号必须跟后台里建的发布完全一致）：
   ```bash
      python3 packaging/release/sign-release.py sign --version x.y.z packaging/linux/dist/TatoTerm-x.y.z-x86_64.AppImage
      python3 packaging/release/sign-release.py sign --version x.y.z packaging/linux/dist/tatoterm_x.y.z_amd64.deb
      
   ```
   每条命令打印一行 base64 签名（也写进同名 `.sig` 文件）。
4. 打开服务器 `/admin/releases/release/add/`：填版本号、渠道、更新说明（Markdown），需要强制升级就填"最低支持版本"；下面每个安装包选平台、格式、上传文件、粘贴签名。签名不对当场会被拒。
5. 核对无误后勾"已发布"。客户端在下一次自动检查（启动后几秒、之后每 6 小时）或手动"检查更新"时就能看到。
安装方式：AppImage 下载后**原子替换**当前运行的那个文件（不需要 root）；deb 用

`pkexec apt-get install` 安装（弹系统授权框）。从 `build/` 直接跑的开发构建只能

检查、不能安装。