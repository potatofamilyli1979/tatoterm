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

# 运行时依赖分两部分。
#
# 1. **链接的共享库交给 dpkg-shlibdeps 自动算**(CPACK_DEBIAN_PACKAGE_SHLIBDEPS)。
#    它按二进制实际的 NEEDED 条目反查所属的包，版本下限取打包机器上各库的
#    shlibs/symbols 信息——在哪台机器上打包，依赖就对应哪台机器的库版本。
#    以前这里是一份手写清单，版本号照抄开发机(Debian sid：Qt 6.10、FreeRDP 3.31)，
#    在 Debian 13 上根本装不上；而且早就跟实际链接的库对不上：列着已经不用的
#    qtermwidget6(终端换成了自绘的 TermWidget)和 sshpass(SSH 改走 libssh)，
#    漏了 libssh、QtWebSockets、OpenSSL、fontconfig。
#
# 2. **运行时按名字加载、ldd 看不到的插件手写在下面。**
#    - libqt6sql6-sqlite：连接列表(ProfileStore)和证书信任库(TrustStore)都是
#      QSqlDatabase("QSQLITE")，没有这个驱动插件数据库打不开。
#    - qt6-svg-plugins：界面图标(左侧图标栏那一排)都是 :/icons/*.svg，没有这个包里的
#      SVG 图片格式插件和图标引擎，图标全是空白。它只是 libqt6gui6 的 Recommends，
#      用 --no-install-recommends 装的环境里不会有。
#    - libqt6waylandclient6(推荐)：Wayland 会话下的原生平台插件；没有的话 Qt
#      退回 XWayland(xcb)，也能用，所以只放 Recommends。
#
# **发布包只在 Debian 13 上打**：packaging/linux/build-deb13.sh 在 debian:13 容器里
# 编译并打包。开发机(sid)太新——在上面编出来的程序要求 glibc 2.42 / Qt 6.10 的
# 符号版本，依赖写得再低，装到 Debian 13(glibc 2.41 / Qt 6.8)上也启动不了；
# 反过来 Debian 13 上打的包在更新的系统上一般能用。
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt6sql6-sqlite, qt6-svg-plugins")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libqt6waylandclient6")

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)

include(CPack)
