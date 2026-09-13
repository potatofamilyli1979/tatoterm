# cmake/Install.cmake
#
# install() 规则 + CPack(DEB) 配置。独立成文件是为了不跟并发编辑
# CMakeLists.txt 的另一个改动(设置面板那一轮加 project(VERSION)/新源文件)
# 产生冲突——CMakeLists.txt 这边只需要在 add_executable(tatoterm ...)/
# target_link_libraries(...) 之后加一行:
#
#   include(cmake/Install.cmake)
#
# 依赖 ${PROJECT_VERSION}(即 project(tatoterm VERSION x.y.z ...) 里的
# VERSION)。如果那次改动还没落地，PROJECT_VERSION 是空字符串，下面对
# CPACK_PACKAGE_VERSION 做了退化处理，不会导致 cpack 直接失败。

include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# install()
# ---------------------------------------------------------------------------

install(TARGETS tatoterm RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

install(FILES ${CMAKE_SOURCE_DIR}/assets/tatoterm.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)

# 随包分发的两份字体许可（Barlow Condensed、未来荧黑/Glow Sans）。SIL OFL 1.1
# 明确要求"分发时带上版权声明和许可全文"，装在 doc 目录下是标准做法。
install(FILES ${CMAKE_SOURCE_DIR}/assets/fonts/OFL.txt
              ${CMAKE_SOURCE_DIR}/assets/fonts/OFL-GlowSans.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/tatoterm)

# hicolor 图标——按标准 freedesktop 目录布局逐个装，不用 glob 整个目录搬，
# 保证只装真正会用到的几个尺寸 + 可缩放 SVG。实际存在的尺寸用
# `ls assets/icons/hicolor/` 核实过，是 16/22/24/32/48/64/128/256 这 8 档。
foreach(_size 16 22 24 32 48 64 128 256)
  if(EXISTS ${CMAKE_SOURCE_DIR}/assets/icons/hicolor/${_size}x${_size}/apps/tatoterm.png)
    install(FILES ${CMAKE_SOURCE_DIR}/assets/icons/hicolor/${_size}x${_size}/apps/tatoterm.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_size}x${_size}/apps)
  endif()
endforeach()

install(FILES ${CMAKE_SOURCE_DIR}/assets/icons/hicolor/scalable/apps/tatoterm.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

# symbolic 变体也已经是 hicolor 布局(assets/icons/hicolor/symbolic/apps/)，
# 按同样的约定装到 hicolor/symbolic/apps/ 下。
# 注意: assets/icons/tatoterm-status.svg 不在任何 hicolor/<context>/apps 形状
# 的目录下(是仓库里托盘图标用的独立文件)，不是 freedesktop 图标主题该装的
# 东西，这里刻意跳过、不猜装到哪个 context。
if(EXISTS ${CMAKE_SOURCE_DIR}/assets/icons/hicolor/symbolic/apps/tatoterm-symbolic.svg)
  install(FILES ${CMAKE_SOURCE_DIR}/assets/icons/hicolor/symbolic/apps/tatoterm-symbolic.svg
          DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)
endif()

# ---------------------------------------------------------------------------
# CPack (DEB)
# ---------------------------------------------------------------------------

set(CPACK_PACKAGE_NAME "tatoterm")
set(CPACK_PACKAGE_VENDOR "TatoTerm")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "本地终端与远程运维客户端")
set(CPACK_PACKAGE_CONTACT "TatoTerm")

if(PROJECT_VERSION)
  set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
else()
  # project(VERSION ...) 还没接进 CMakeLists.txt 时的退化占位——正式合并后
  # PROJECT_VERSION 会有真实值，这个分支不会被走到。
  set(CPACK_PACKAGE_VERSION "0.0.0-dev")
endif()

set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_GENERATOR "DEB")

set(CPACK_DEBIAN_PACKAGE_MAINTAINER "TatoTerm")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/tatoterm/tatoterm")

# 运行时依赖——来自对 build/tatoterm 的真实 ldd 输出，逐个 so 用
# `dpkg -S /usr/lib/x86_64-linux-gnu/<soname>` 反查所属的 Debian 包名，
# 版本下限取当前开发机上 `dpkg -l` 实际安装的版本号。只列直接链接的库
# (Qt6 各模块、qtermwidget6、qt6keychain、spice-client-glib、libvncclient、
# freerdp3 三件套)；libc6/libstdc++6/libgcc-s1 等基础运行时库以及
# gstreamer/ffmpeg 编解码器那一层长长的传递依赖交给 apt 通过这些包自己的
# Depends 字段解析，不在这里手写。
#
# sshpass 是唯一的例外——它不是 tatoterm 二进制链接的库(不会出现在 ldd
# 输出里)，是 SshSession 运行时用 QStandardPaths::findExecutable() 现查的
# 一个外部命令行工具，用来把已保存的密码通过 `sshpass -e ssh ...` 自动喂给
# SSH 密码认证(见 terminal/sshsession.cpp)。没有它这个功能不是不能用——
# SshSession 会静默退回"ssh 自己在终端里交互式问密码"这个一直存在的行为，
# 不会崩/不会报错——列进 Depends 纯粹是不想让用户自己再手动装一遍，随包
# 一起装上就行。版本号取 `apt-cache policy sshpass` 的候选版本。
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "libqt6widgets6 (>= 6.10.2), \
libqt6gui6 (>= 6.10.2), \
libqt6core6t64 (>= 6.10.2), \
libqt6network6 (>= 6.10.2), \
libqt6sql6 (>= 6.10.2), \
libqt6dbus6 (>= 6.10.2), \
libqt6keychain1 (>= 0.17.0), \
libqtermwidget6-2 (>= 2.4.0), \
libspice-client-glib-2.0-8 (>= 0.42), \
libvncclient1 (>= 0.9.15), \
libfreerdp3-3 (>= 3.31.0), \
libfreerdp-client3-3 (>= 3.31.0), \
libwinpr3-3 (>= 3.31.0), \
sshpass (>= 1.10)")

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)

include(CPack)
