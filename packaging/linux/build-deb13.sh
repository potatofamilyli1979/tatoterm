#!/usr/bin/env bash
#
# packaging/linux/build-deb13.sh
#
# 打出 Linux 发布包：在 debian:13 容器里编译一次，同一份构建产出两个包，再回到宿主机
# 上分别签名。
#   - tatoterm_<版本>_amd64.deb         给 Debian 13 用(依赖取 Debian 13 仓库的包名/版本)
#   - TatoTerm-<版本>-x86_64.AppImage   给其它发行版用，最低到 Ubuntu 24.04
#
# 为什么不在开发机上直接打：开发机是 Debian sid，编出来的程序要求 glibc 2.42 /
# Qt 6.10 的符号版本，装到 Debian 13(glibc 2.41 / Qt 6.8)上启动不了，deb 的依赖
# 写得再低也没用。
#
# 为什么 Debian 13 上打的 AppImage 能跑在 Ubuntu 24.04(glibc 2.39)上：AppImage 不打包
# glibc，看的是程序和打进去的库实际引用的 glibc 符号版本，不是构建机 glibc 的版本号。
# 实测 Debian 13 这份构建：程序本身最高要 GLIBC_2.34，依赖的其余 194 个库没有一个要
# 高于 2.39 的；libstdc++ 最高要 GLIBCXX_3.4.29，Ubuntu 24.04 自带的到 3.4.33。
# 以后 Debian 13 的库更新了，这个结论要重新量一次(见 README)。
#
# 依赖(Depends)由 dpkg-shlibdeps 在容器里按实际链接的库自动生成，见
# cmake/Install.cmake。
#
# 用法：
#   packaging/linux/build-deb13.sh            编译 + 打包 + 签名
#   SKIP_SIGN=1 packaging/linux/build-deb13.sh 只编译打包，不签名(自测用)
#
# 环境变量：
#   TATOTERM_RELEASE_PUBKEY  编进程序的升级验签公钥，默认用正式公钥(公钥不是秘密)
#   PROXYCHAINS_CONF         访问 GitHub 用的 proxychains 配置，默认 /etc/proxychains4.conf；
#                            文件不存在就直连
#   DEBIAN_MIRROR            构建镜像时用的 apt 镜像站，默认清华；设成空字符串则用官方源
#
# 产物：packaging/linux/dist/ 下的 deb 和 AppImage(各带 .sig)
# 增量构建目录：packaging/linux/.cache/deb13-build(两者都已在 .gitignore 里)

set -euo pipefail

REPO=$(cd "$(dirname "$0")/../.." && pwd)
IMAGE=tatoterm-build-deb13
PUBKEY=${TATOTERM_RELEASE_PUBKEY:-3Ha9KJ3RYVx0a01k9feWC4CtUZfY8lIwL41t5XzhMPI=}
DIST=$REPO/packaging/linux/dist
CACHE=$REPO/packaging/linux/.cache/deb13-build
# linuxdeploy 等打包工具的下载缓存，跟宿主机上直接跑 build-appimage.sh 共用一份
TOOLS=$REPO/packaging/linux/.cache

# GitHub 走代理：只读挂载宿主机的 proxychains 配置，只给需要访问 GitHub 的命令加前缀
# (CMake 配置时 git 拉 libvterm、build-appimage.sh 下载 linuxdeploy)。不把代理地址拼成
# ALL_PROXY 传进容器——配置里带着账号密码，放进环境变量会出现在 docker inspect/进程列表里。
# apt 不经过代理，直连镜像站。
PROXYCHAINS_CONF=${PROXYCHAINS_CONF:-/etc/proxychains4.conf}
PROXY_MOUNT=()
PROXY_WRAP=""
if [ -f "$PROXYCHAINS_CONF" ]; then
    PROXY_MOUNT=(-v "$PROXYCHAINS_CONF:/etc/proxychains4.conf:ro")
    PROXY_WRAP="proxychains4 -q"
    echo "GitHub 走 proxychains：$PROXYCHAINS_CONF"
else
    echo "没有 $PROXYCHAINS_CONF，GitHub 直连"
fi

VERSION=$(sed -n 's/^project(tatoterm VERSION \([0-9.]*\).*/\1/p' "$REPO/CMakeLists.txt")
if [ -z "$VERSION" ]; then
    echo "从 CMakeLists.txt 读不到版本号" >&2
    exit 1
fi
DEB=tatoterm_${VERSION}_amd64.deb
APPIMAGE=TatoTerm-${VERSION}-x86_64.AppImage

mkdir -p "$DIST" "$CACHE"
# apt 装依赖走镜像站直连，不经过代理：国内镜像直连最快，代理反而绕远。
docker build -t "$IMAGE" \
    --build-arg DEBIAN_MIRROR="${DEBIAN_MIRROR-mirrors.tuna.tsinghua.edu.cn}" \
    --build-arg http_proxy= --build-arg https_proxy= --build-arg HTTP_PROXY= --build-arg HTTPS_PROXY= \
    "$REPO/packaging/linux/deb13"

# 只删这一版本的旧产物，dist/ 里别的文件不动
rm -f "$DIST/$DEB" "$DIST/$DEB.sig" "$DIST/$APPIMAGE" "$DIST/$APPIMAGE.sig"

# --user：产物归当前用户，不留一堆 root 文件；HOME 指到 /tmp，git(FetchContent)要用。
# --network host：代理如果只监听 127.0.0.1，容器里也能连到。
docker run --rm --network host \
    --user "$(id -u):$(id -g)" -e HOME=/tmp \
    "${PROXY_MOUNT[@]}" \
    -v "$REPO:/src:ro" -v "$CACHE:/build" -v "$DIST:/out" -v "$TOOLS:/tools" \
    "$IMAGE" bash -euc "
        $PROXY_WRAP cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release -DTATOTERM_RELEASE_PUBKEY='$PUBKEY'
        cmake --build /build -j\$(nproc)
        cd /build && cpack -G DEB
        cp /build/$DEB /out/
        echo
        echo '=== 生成的依赖 ==='
        dpkg-deb -f /out/$DEB Depends Recommends

        echo
        echo '=== AppImage ==='
        # 容器里没有 FUSE：linuxdeploy/appimagetool 这几个工具本身是 AppImage，解包后运行。
        export APPIMAGE_EXTRACT_AND_RUN=1
        BUILD_DIR=/build APPDIR=/tmp/AppDir DIST_DIR=/out CACHE_DIR=/tools DOWNLOAD_WRAPPER='$PROXY_WRAP' \\
            bash /src/packaging/linux/build-appimage.sh
    "

for f in "$DEB" "$APPIMAGE"; do
    [ -f "$DIST/$f" ] || { echo "没有生成 $DIST/$f" >&2; exit 1; }
done
if [ "${SKIP_SIGN:-}" = 1 ]; then
    echo "已跳过签名"
else
    for f in "$DEB" "$APPIMAGE"; do
        "$REPO/packaging/release/sign-release.py" sign --version "$VERSION" "$DIST/$f"
    done
fi
echo "完成："
echo "  $DIST/$DEB"
echo "  $DIST/$APPIMAGE"
