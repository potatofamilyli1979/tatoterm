# Debian 13 发布包(deb + AppImage)的构建环境，由 packaging/linux/build-deb13.sh 使用。
# proxychains4：GitHub(拉 libvterm、下载 linuxdeploy)要走宿主机 /etc/proxychains4.conf 里的代理，
# 见 build-deb13.sh。apt 不经过它，直连镜像站。
# qt6-wayland、libqt6sql6-sqlite、qt6-svg-plugins 是给 AppImage 用的：linuxdeploy-plugin-qt
# 只从系统 Qt 里复制插件，没装就打不进 Wayland 平台插件、SQLite 驱动和 SVG 插件。
# qt6-svg-plugins 只是 libqt6gui6 的 Recommends，而镜像用 --no-install-recommends 装包，
# 漏了它的后果是界面上所有 SVG 图标(侧边栏那一排)全是空白——实测踩过。
# 依赖全部取 Debian 13 仓库自带的版本(Qt 6.8、FreeRDP 3.15、libssh 0.11 ...)，
# 做成镜像是为了只装一次：之后每次打包直接复用，不用重新下载。
FROM debian:13

# apt 源。默认清华镜像：国内直连官方源(deb.debian.org)装这一堆依赖要二十多分钟，
# 走镜像几分钟。传空值(--build-arg DEBIAN_MIRROR=)就保持官方源不动，国外机器用。
# 安全更新源(security.debian.org)一并替换，清华镜像同样提供 debian-security。
ARG DEBIAN_MIRROR=mirrors.tuna.tsinghua.edu.cn
RUN if [ -n "$DEBIAN_MIRROR" ]; then \
      sed -i -e "s#http://deb.debian.org#http://$DEBIAN_MIRROR#g" \
             -e "s#http://security.debian.org#http://$DEBIAN_MIRROR#g" \
             /etc/apt/sources.list.d/debian.sources; \
    fi

RUN apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config git ca-certificates file dpkg-dev \
      qt6-base-dev qt6-websockets-dev qt6-tools-dev qt6-tools-dev-tools qt6-l10n-tools libgl-dev \
      qtkeychain-qt6-dev libssh-dev libspice-client-glib-2.0-dev libvncserver-dev \
      freerdp3-dev libssl-dev libfontconfig-dev \
      qt6-wayland libqt6sql6-sqlite qt6-svg-plugins curl proxychains4 \
 && rm -rf /var/lib/apt/lists/*
