#!/usr/bin/env bash
#
# packaging/linux/build-appimage.sh
#
# 打包出一个 TatoTerm-<version>-x86_64.AppImage。
#
# 构建策略(明确记录，免得以后看脚本的人猜):
#   - 如果仓库根目录下已经有 build/ 目录(即已经手动跑过
#     `cmake -S . -B build && cmake --build build`)，直接复用它，不重新配置/
#     编译，节约时间——这是本地开发时的常见情况。
#   - 如果 build/ 不存在(比如 CI 里一个干净 checkout)，这个脚本自己做一次
#     Release 配置 + 构建，保证脚本能独立跑通，不强制要求调用方先手动构建。
#
# AppDir 的内容完全由 `cmake --install build --prefix packaging/linux/AppDir/usr`
# 产出——复用 cmake/Install.cmake 里的 install() 规则，不在这个脚本里手工
# cp 任何文件，保证"哪些文件会被打包"只有一份真相(cmake/Install.cmake)。
#
# **发布用的 AppImage 由 packaging/linux/build-deb13.sh 在 debian:13 容器里调用本脚本打出**：
# AppImage 不打包 glibc，在哪台机器上构建，就要求目标机器的 glibc 不低于它实际用到的
# 版本。在开发机(sid)上直接跑本脚本打出的包，只适合本机自测。
#
# 依赖 FreeRDP3/spice-client-glib/libvncclient/libssh/qt6keychain 这些
# 非标准库——linuxdeploy 按 ldd 输出扫描可执行文件的依赖并打包进 AppDir/usr/lib，
# 只有内核级别的系统库(libc/libm/libGL 等驱动强相关的库)会被排除在外，交由
# 目标机器自带。脚本最后会打印一次 AppImage 里 usr/lib 下实际打包了哪些 .so，
# 方便肉眼确认这几个库真的进去了，而不是被静默漏掉。

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
# 四个目录都可以用同名环境变量覆盖。packaging/linux/build-deb13.sh 在 debian:13 容器
# 里调用本脚本时靠这个：源码只读挂载，构建目录用容器那份(Debian 13 的库)，AppDir
# 放容器自己的临时目录——它开头要 rm -rf，挂载点删不掉。
BUILD_DIR="${BUILD_DIR:-$REPO_ROOT/build}"
APPDIR="${APPDIR:-$SCRIPT_DIR/AppDir}"
DIST_DIR="${DIST_DIR:-$SCRIPT_DIR/dist}"
CACHE_DIR="${CACHE_DIR:-$SCRIPT_DIR/.cache}"

ARCH="x86_64"

log() { echo "[build-appimage] $*"; }

# ---------------------------------------------------------------------------
# 1. 构建(如果需要)
# ---------------------------------------------------------------------------

if [ ! -d "$BUILD_DIR" ]; then
  log "build/ 不存在，先做一次全新配置 + 构建..."
  cmake -S "$REPO_ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
  cmake --build "$BUILD_DIR" -j "$(nproc)"
else
  log "复用已存在的 $BUILD_DIR (假设已经跑过 cmake --build)"
fi

if [ ! -x "$BUILD_DIR/tatoterm" ]; then
  echo "[build-appimage] 错误: $BUILD_DIR/tatoterm 不存在或不可执行，构建似乎没成功" >&2
  exit 1
fi

# ---------------------------------------------------------------------------
# 2. 读取版本号——跟 CMake 配置阶段的 PROJECT_VERSION 保持一致
#    (project(tatoterm VERSION x.y.z ...) 落地之后 CMakeCache.txt 里会有
#    CMAKE_PROJECT_VERSION:STATIC=x.y.z；落地之前退化成 0.0.0-dev，不让脚本
#    因为拿不到版本号直接失败)。
# ---------------------------------------------------------------------------

VERSION="$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$BUILD_DIR/CMakeCache.txt" 2>/dev/null | head -n1)"
if [ -z "${VERSION:-}" ]; then
  VERSION="0.0.0-dev"
  log "警告: 在 CMakeCache.txt 里没找到 CMAKE_PROJECT_VERSION，用占位版本号 $VERSION"
fi
export VERSION
log "打包版本号: $VERSION"

# ---------------------------------------------------------------------------
# 3. 用 cmake --install 重建 AppDir——跟 cmake/Install.cmake 的 install()
#    规则复用同一份真相，不手工复制文件。
# ---------------------------------------------------------------------------

log "清理并重建 AppDir..."
rm -rf "$APPDIR"
mkdir -p "$APPDIR"
cmake --install "$BUILD_DIR" --prefix "$APPDIR/usr"

# OpenSSL 3 的 legacy provider（RDP NLA 的 MD4）在 AppImage 里也要自带：
# 宿主机可能没装 legacy.so，或者模块目录跟构建机不同。主程序启动时
# opensslmodules::configure() 会找 usr/lib/ossl-modules。
OSSL_MODULES_DIR="$(openssl version -m 2>/dev/null | sed -n 's/^MODULESDIR: "\(.*\)"$/\1/p')"
if [ -n "${OSSL_MODULES_DIR:-}" ] && [ -f "$OSSL_MODULES_DIR/legacy.so" ]; then
  mkdir -p "$APPDIR/usr/lib/ossl-modules"
  cp "$OSSL_MODULES_DIR/legacy.so" "$APPDIR/usr/lib/ossl-modules/legacy.so"
  log "已打包 OpenSSL legacy provider: $OSSL_MODULES_DIR/legacy.so"
else
  log "警告: 没找到 OpenSSL legacy.so，RDP NLA 在缺少该模块的机器上可能认证失败"
fi

if [ ! -f "$APPDIR/usr/bin/tatoterm" ] || \
   [ ! -f "$APPDIR/usr/share/applications/tatoterm.desktop" ] || \
   [ ! -f "$APPDIR/usr/share/icons/hicolor/256x256/apps/tatoterm.png" ]; then
  cat >&2 <<EOF
[build-appimage] 错误: cmake --install 之后 AppDir 里缺文件，
说明 cmake/Install.cmake 的 install() 规则没有生效——
先确认 CMakeLists.txt 里已经加了 include(cmake/Install.cmake)。
EOF
  exit 1
fi

# ---------------------------------------------------------------------------
# 4. 定位 linuxdeploy / linuxdeploy-plugin-qt / appimagetool
#    优先用 PATH 里已装好的版本；都没有的话，下载官方 continuous release 的
#    AppImage 格式二进制到本地缓存目录(这几个工具本身就是以自包含 AppImage
#    形式发布的，是社区标准做法)。
# ---------------------------------------------------------------------------

find_tool() {
  local name="$1" cached="$2" url="$3"
  if command -v "$name" >/dev/null 2>&1; then
    command -v "$name"
    return
  fi
  if [ -x "$cached" ]; then
    echo "$cached"
    return
  fi
  mkdir -p "$CACHE_DIR"
  # 这句必须走 stderr：find_tool 的输出是被 $(...) 捕获成路径的，日志混进
  # stdout 会让调用方拿到的"路径"变成一整段文字(实测就是这里踩的)。
  log "$name 未安装，从 $url 下载到 $cached ..." >&2
  # DOWNLOAD_WRAPPER：比如 "proxychains4 -q"，GitHub 要走代理时由调用方传进来。
  ${DOWNLOAD_WRAPPER:-} curl -fL --retry 3 -o "$cached" "$url"
  chmod +x "$cached"
  echo "$cached"
}

LINUXDEPLOY="$(find_tool linuxdeploy \
  "$CACHE_DIR/linuxdeploy-$ARCH.AppImage" \
  "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$ARCH.AppImage")"

LINUXDEPLOY_PLUGIN_QT="$(find_tool linuxdeploy-plugin-qt \
  "$CACHE_DIR/linuxdeploy-plugin-qt-$ARCH.AppImage" \
  "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$ARCH.AppImage")"

# appimagetool 本身 linuxdeploy 在 --output appimage 时会自动按需下载，
# 但沙箱/离线环境里自动下载经常不可靠，这里显式预取一份并通过 PATH 暴露给它，
# 避免 linuxdeploy 在最后一步又发起一次网络请求。
APPIMAGETOOL="$(find_tool appimagetool \
  "$CACHE_DIR/appimagetool-$ARCH.AppImage" \
  "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-$ARCH.AppImage")"
export PATH="$(dirname "$APPIMAGETOOL"):$PATH"
# linuxdeploy 按名字 "appimagetool" 找工具，缓存文件名不叫这个，建个软链接。
if [ ! -e "$CACHE_DIR/appimagetool" ]; then
  ln -sf "$(basename "$APPIMAGETOOL")" "$CACHE_DIR/appimagetool" 2>/dev/null || true
fi
export PATH="$CACHE_DIR:$PATH"

# type2 runtime：appimagetool 打 AppImage 时要用它，默认行为是**每次自己去
# GitHub 下一份**。网络不稳时这一步会直接失败(实测 "Failed to download runtime:
# server returned status code 0"，前面所有步骤都成功、只卡在最后一步)，而且每次
# 构建都重复下载。跟上面三个工具一样预取到缓存里，再用 --runtime-file 显式交给
# appimagetool——顺带让整个打包流程除第一次外不再需要访问 GitHub。
RUNTIME_FILE="$(find_tool runtime \
  "$CACHE_DIR/runtime-$ARCH" \
  "https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-$ARCH")"

# ---------------------------------------------------------------------------
# 5. linuxdeploy-plugin-qt 需要 qmake 在 PATH 或者 QMAKE 环境变量里能找到。
# ---------------------------------------------------------------------------

if [ -z "${QMAKE:-}" ]; then
  if command -v qmake6 >/dev/null 2>&1; then
    export QMAKE="$(command -v qmake6)"
  elif command -v qmake >/dev/null 2>&1; then
    export QMAKE="$(command -v qmake)"
  else
    echo "[build-appimage] 错误: 找不到 qmake6/qmake，linuxdeploy-plugin-qt 需要它定位 Qt 安装" >&2
    exit 1
  fi
fi
log "使用 QMAKE=$QMAKE"

# ---------------------------------------------------------------------------
# 5b. Qt 平台插件：wayland 也要打包，不能只有 xcb
#
# linuxdeploy-plugin-qt 默认只复制 platforms/libqxcb.so。但 Wayland 桌面
# (GNOME/KDE) 的会话里普遍会导出 QT_QPA_PLATFORM=wayland，而 Qt 一旦被
# 显式指定平台就不会自动回退到 xcb，缺少 wayland 插件时直接启动失败：
#   qt.qpa.plugin: Could not find the Qt platform plugin "wayland" in ""
#   Available platform plugins are: xcb.
# 所以要显式把 wayland 平台插件也带上：
#   - Qt6：platforms/libqwayland.so 单个文件
#   - Qt5：platforms/libqwayland-generic.so + libqwayland-egl.so
# 用 EXTRA_PLATFORM_PLUGINS 告诉插件(这是 linuxdeploy-plugin-qt 支持的变量)，
# 由它负责定位 + 复制，跟其它插件走同一套逻辑，不手工 cp。
# ---------------------------------------------------------------------------

QT_PLUGINS_DIR="$("$QMAKE" -query QT_INSTALL_PLUGINS 2>/dev/null || true)"
if [ -z "$QT_PLUGINS_DIR" ] || [ ! -d "$QT_PLUGINS_DIR/platforms" ]; then
  log "警告: qmake -query QT_INSTALL_PLUGINS 没拿到有效的插件目录($QT_PLUGINS_DIR)，跳过 wayland 插件检查"
  QT_PLUGINS_DIR=""
fi

WAYLAND_PLATFORMS=""
if [ -n "$QT_PLUGINS_DIR" ]; then
  WAYLAND_PLATFORMS="$(find "$QT_PLUGINS_DIR/platforms" -maxdepth 1 -name 'libqwayland*.so' -printf '%f\n' 2>/dev/null | sort | paste -sd';')"
fi

if [ -n "$WAYLAND_PLATFORMS" ]; then
  export EXTRA_PLATFORM_PLUGINS="$WAYLAND_PLATFORMS"
  log "额外打包 Qt 平台插件: $EXTRA_PLATFORM_PLUGINS"
else
  log "警告: 系统 Qt 里没有 wayland 平台插件(没装 qt6-wayland?)——"
  log "      打出来的 AppImage 在 Wayland 会话下要手动 QT_QPA_PLATFORM=xcb 才能启动"
fi

# 光有 platforms/libqwayland.so 还不够，wayland QPA 运行时还会去这几个目录
# 找子插件：窗口创建要 wayland-shell-integration(xdg-shell 等)、GL 渲染要
# wayland-graphics-integration-client、客户端装饰要 wayland-decoration-client。
# linuxdeploy-plugin-qt 不会自动带这些目录，手工从系统 Qt 插件目录复制进
# AppDir——它们只依赖已经打包好的 libQt6*/libwayland*/libxkbcommon，不引入
# 新的第三方依赖(decoration 里的 libadwaita 也只是 Qt 自己的实现，不依赖 GTK)。
copy_qt_plugin_dir() {
  local rel="$1" src="$QT_PLUGINS_DIR/$1" dest="$APPDIR/usr/plugins/$1" n
  [ -d "$src" ] || return 0
  mkdir -p "$dest"
  find "$src" -maxdepth 1 -type f -name '*.so' -exec cp -a {} "$dest/" \;
  n="$(find "$dest" -maxdepth 1 -name '*.so' | wc -l)"
  log "  打包 Qt 插件目录: $rel ($n 个)"
}

if [ -n "$WAYLAND_PLATFORMS" ]; then
  for rel in wayland-shell-integration wayland-decoration-client wayland-graphics-integration-client; do
    copy_qt_plugin_dir "$rel"
  done
fi

# iconengines：QIcon 加载 .svg 走的是 SVG 图标引擎(libqsvgicon.so)。linuxdeploy-plugin-qt
# 只部署 imageformats 那一组，不带这个目录——界面上那些 :/icons/*.svg 图标在 AppImage 里
# 因此可能画不出来(实测 Ubuntu 24.04 上侧边栏图标全空白，起因是构建镜像连 qt6-svg-plugins
# 都没装；补上包之后 imageformats/libqsvg.so 有了，iconengines 仍然是空的)。
copy_qt_plugin_dir iconengines

export PATH="$(dirname "$LINUXDEPLOY_PLUGIN_QT"):$PATH"

# ---------------------------------------------------------------------------
# 5c. 被 linuxdeploy 排除名单挡掉、但必须随包带的库
#
# linuxdeploy 默认不打包一批"系统一定有"的库(glibc、GL、X11、fontconfig……)，运行时
# 用目标机器自带的。大多数没问题，但有的库版本跟构建机差太多时，打进包里的其它库会
# 调到目标机器上没有的新函数。实测(Debian 13 构建，Ubuntu 24.04 运行)：
#   libgcrypt.so.20(打包了，Debian 13 版) 调用 gpgrt_add_post_log_func，而
#   libgpg-error.so.0(被排除，用 Ubuntu 24.04 自带的旧版) 里没有这个函数，
#   启动直接 "symbol lookup error"。
# 做法：跑 linuxdeploy 之前自己把这些库复制进 AppDir/usr/lib。linuxdeploy 只是不主动
# 部署它们，不会删掉已经在 AppDir 里的文件；打包进来的 libgcrypt 按 $ORIGIN 找依赖，
# 会优先用包里这份新版。以后遇到同类问题往下面列表里加。
#
# 核对办法(README 里有完整命令)：在目标系统上把包里所有 ELF 需要的外部符号，跟
# "包内库 + 系统库"导出的符号比一遍，找不到定义的必须是 0 个。
# ---------------------------------------------------------------------------

FORCE_BUNDLE_LIBS=(libgpg-error.so.0)
mkdir -p "$APPDIR/usr/lib"
for soname in "${FORCE_BUNDLE_LIBS[@]}"; do
  src="$(ldd "$BUILD_DIR/tatoterm" | awk -v n="$soname" '$1==n{print $3}')"
  if [ -z "$src" ] || [ ! -f "$src" ]; then
    log "警告: 程序的依赖里没有 $soname，跳过强制打包"
    continue
  fi
  cp -L "$src" "$APPDIR/usr/lib/$soname"
  log "强制打包(排除名单里的库): $soname <- $src"
done

# ---------------------------------------------------------------------------
# 6. 跑 linuxdeploy 部署依赖，再用 appimagetool 打包
#
# 不用 linuxdeploy 的 `--output appimage`：那一步它会自己调 appimagetool，而
# 我们想显式指定 --runtime-file(见上面 RUNTIME_FILE)。linuxdeploy 只做部署
# (--appdir)时不会打包，等效于原来那一步的前半段。
# ---------------------------------------------------------------------------

mkdir -p "$DIST_DIR"

log "运行 linuxdeploy (--plugin qt) 部署依赖..."
"$LINUXDEPLOY" \
  --appdir "$APPDIR" \
  -e "$APPDIR/usr/bin/tatoterm" \
  -d "$APPDIR/usr/share/applications/tatoterm.desktop" \
  -i "$APPDIR/usr/share/icons/hicolor/256x256/apps/tatoterm.png" \
  --plugin qt

FINAL="$DIST_DIR/TatoTerm-$VERSION-$ARCH.AppImage"
rm -f "$FINAL"
log "用 appimagetool 打包(runtime: $RUNTIME_FILE)..."
ARCH="$ARCH" "$APPIMAGETOOL" --runtime-file "$RUNTIME_FILE" "$APPDIR" "$FINAL"
chmod +x "$FINAL"

log "完成: $FINAL"

# ---------------------------------------------------------------------------
# 7. 打包完直接列一下 usr/lib 下实际打包进去的库，人工确认 FreeRDP/SPICE/
#    VNC/qtkeychain 这些非标准库真的被 linuxdeploy 扫进来了，不是静默缺失。
# ---------------------------------------------------------------------------

log "AppDir/usr/lib 下打包的第三方库:"
if [ -d "$APPDIR/usr/lib" ]; then
  ls "$APPDIR/usr/lib" | grep -Ei 'freerdp|winpr|spice|vnc|keychain|ssh' || \
    log "警告: 在 AppDir/usr/lib 里没看到 FreeRDP/SPICE/VNC/qtkeychain/libssh 相关的库，需要人工检查是不是被漏掉了"
else
  log "警告: $APPDIR/usr/lib 不存在"
fi

# 平台插件单独列一遍：Wayland 会话下 QT_QPA_PLATFORM=wayland 是常态，
# 这里看不到 libqwayland*.so 就说明目标机器上又要报
# "Could not find the Qt platform plugin \"wayland\"" 了。
log "AppDir/usr/plugins/platforms 下的平台插件:"
if [ -d "$APPDIR/usr/plugins/platforms" ]; then
  ls "$APPDIR/usr/plugins/platforms" | sed 's/^/  /'
  if ! ls "$APPDIR/usr/plugins/platforms" | grep -q 'libqwayland'; then
    log "警告: 没有打包 wayland 平台插件，Wayland 会话下需要 QT_QPA_PLATFORM=xcb 才能启动"
  fi
else
  log "警告: $APPDIR/usr/plugins/platforms 不存在"
fi
