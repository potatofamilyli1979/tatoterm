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
# 依赖 FreeRDP3/spice-client-glib/libvncclient/qtermwidget6/qt6keychain 这些
# 非标准库——linuxdeploy 按 ldd 输出扫描可执行文件的依赖并打包进 AppDir/usr/lib，
# 只有内核级别的系统库(libc/libm/libGL 等驱动强相关的库)会被排除在外，交由
# 目标机器自带。脚本最后会打印一次 AppImage 里 usr/lib 下实际打包了哪些 .so，
# 方便肉眼确认这几个库真的进去了，而不是被静默漏掉。

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
BUILD_DIR="$REPO_ROOT/build"
APPDIR="$SCRIPT_DIR/AppDir"
DIST_DIR="$SCRIPT_DIR/dist"
CACHE_DIR="$SCRIPT_DIR/.cache"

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
  log "$name 未安装，从 $url 下载到 $cached ..."
  curl -fL --retry 3 -o "$cached" "$url"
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

export PATH="$(dirname "$LINUXDEPLOY_PLUGIN_QT"):$PATH"

# ---------------------------------------------------------------------------
# 6. 跑 linuxdeploy，生成 AppImage
# ---------------------------------------------------------------------------

mkdir -p "$DIST_DIR"
pushd "$DIST_DIR" >/dev/null

log "运行 linuxdeploy (--plugin qt --output appimage)..."
"$LINUXDEPLOY" \
  --appdir "$APPDIR" \
  -e "$APPDIR/usr/bin/tatoterm" \
  -d "$APPDIR/usr/share/applications/tatoterm.desktop" \
  -i "$APPDIR/usr/share/icons/hicolor/256x256/apps/tatoterm.png" \
  --plugin qt \
  --output appimage

popd >/dev/null

# linuxdeploy 产出的文件名形如 TatoTerm-x86_64.AppImage 或
# tatoterm-<version>-x86_64.AppImage，具体看它怎么读 desktop 文件里的
# Name= 字段——统一改名成约定的 TatoTerm-<version>-x86_64.AppImage。
PRODUCED="$(find "$DIST_DIR" -maxdepth 1 -iname '*.AppImage' -newer "$APPDIR/usr/bin/tatoterm" | head -n1)"
if [ -z "$PRODUCED" ]; then
  echo "[build-appimage] 错误: linuxdeploy 声称成功但 dist/ 下没找到 .AppImage 产物" >&2
  exit 1
fi

FINAL="$DIST_DIR/TatoTerm-$VERSION-$ARCH.AppImage"
if [ "$PRODUCED" != "$FINAL" ]; then
  mv -f "$PRODUCED" "$FINAL"
fi
chmod +x "$FINAL"

log "完成: $FINAL"

# ---------------------------------------------------------------------------
# 7. 打包完直接列一下 usr/lib 下实际打包进去的库，人工确认 FreeRDP/SPICE/
#    VNC/qtkeychain 这些非标准库真的被 linuxdeploy 扫进来了，不是静默缺失。
# ---------------------------------------------------------------------------

log "AppDir/usr/lib 下打包的第三方库:"
if [ -d "$APPDIR/usr/lib" ]; then
  ls "$APPDIR/usr/lib" | grep -Ei 'freerdp|winpr|spice|vnc|keychain|qtermwidget' || \
    log "警告: 在 AppDir/usr/lib 里没看到 FreeRDP/SPICE/VNC/qtkeychain/qtermwidget 相关的库，需要人工检查是不是被漏掉了"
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
