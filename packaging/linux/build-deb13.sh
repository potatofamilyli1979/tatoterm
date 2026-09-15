#!/usr/bin/env bash
#
# packaging/linux/build-deb13.sh
#
# 打出发布用的 deb：在 debian:13 容器里编译 + cpack，再回到宿主机上签名。
#
# 为什么不在开发机上直接打：开发机是 Debian sid，编出来的程序要求 glibc 2.42 /
# Qt 6.10 的符号版本，装到 Debian 13(glibc 2.41 / Qt 6.8)上启动不了，deb 的依赖
# 写得再低也没用。发布只出 Debian 13 的包，它在更新的系统上一般也能用。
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
#   http_proxy/https_proxy   宿主机设了就原样传进容器(拉 libvterm 用)
#   DEBIAN_MIRROR            构建镜像时用的 apt 镜像站，默认清华；设成空字符串则用官方源
#
# 产物：packaging/linux/dist/tatoterm_<版本>_amd64.deb(+ .sig)
# 增量构建目录：packaging/linux/.cache/deb13-build(两者都已在 .gitignore 里)

set -euo pipefail

REPO=$(cd "$(dirname "$0")/../.." && pwd)
IMAGE=tatoterm-build-deb13
PUBKEY=${TATOTERM_RELEASE_PUBKEY:-3Ha9KJ3RYVx0a01k9feWC4CtUZfY8lIwL41t5XzhMPI=}
DIST=$REPO/packaging/linux/dist
CACHE=$REPO/packaging/linux/.cache/deb13-build

VERSION=$(sed -n 's/^project(tatoterm VERSION \([0-9.]*\).*/\1/p' "$REPO/CMakeLists.txt")
if [ -z "$VERSION" ]; then
    echo "从 CMakeLists.txt 读不到版本号" >&2
    exit 1
fi
DEB=tatoterm_${VERSION}_amd64.deb

mkdir -p "$DIST" "$CACHE"
# apt 装依赖走镜像站直连，不经过代理：国内镜像直连最快，代理反而绕远。
docker build -t "$IMAGE" \
    --build-arg DEBIAN_MIRROR="${DEBIAN_MIRROR-mirrors.tuna.tsinghua.edu.cn}" \
    --build-arg http_proxy= --build-arg https_proxy= --build-arg HTTP_PROXY= --build-arg HTTPS_PROXY= \
    "$REPO/packaging/linux/deb13"

# 只删这一版本的旧产物，dist/ 里别的文件不动
rm -f "$DIST/$DEB" "$DIST/$DEB.sig"

# --user：产物归当前用户，不留一堆 root 文件；HOME 指到 /tmp，git(FetchContent)要用。
# --network host：宿主机的代理如果只监听 127.0.0.1，容器里也能连到。
docker run --rm --network host \
    -e http_proxy -e https_proxy -e HTTP_PROXY -e HTTPS_PROXY \
    --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$REPO:/src:ro" -v "$CACHE:/build" -v "$DIST:/out" \
    "$IMAGE" bash -euc "
        cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release -DTATOTERM_RELEASE_PUBKEY='$PUBKEY'
        cmake --build /build -j\$(nproc)
        cd /build && cpack -G DEB
        cp /build/$DEB /out/
        echo
        echo '=== 生成的依赖 ==='
        dpkg-deb -f /out/$DEB Depends Recommends
    "

if [ "${SKIP_SIGN:-}" = 1 ]; then
    echo "已跳过签名：$DIST/$DEB"
else
    "$REPO/packaging/release/sign-release.py" sign --version "$VERSION" "$DIST/$DEB"
fi
echo "完成：$DIST/$DEB"
