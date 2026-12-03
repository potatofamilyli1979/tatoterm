# cmake/Dependencies.cmake
#
# 第三方依赖的查找，按平台分流。独立成文件的原因跟 Install.cmake 一样：
# 主 CMakeLists.txt 里那一长串源文件清单是两个平台共用、且经常被并发编辑的，
# 平台差异全塞在那里会让每次合并都变成冲突现场。
#
# 这个文件对外的约定是**一组名字统一的 INTERFACE 目标**，主 CMakeLists.txt
# 只管 link 它们，不关心底下是 pkg-config 还是 find_package 还是手写路径：
#
#   tatoterm::keychain     qtkeychain
#   tatoterm::libssh       libssh >= 0.11
#   tatoterm::spice        spice-client-glib-2.0   (TATOTERM_WITH_SPICE)
#   tatoterm::vnc          libvncclient            (TATOTERM_WITH_VNC)
#   tatoterm::freerdp      freerdp3 + client + winpr (TATOTERM_WITH_RDP)
#   tatoterm::fontconfig   fontconfig（可选，找不到就不定义这个目标）
#
# 同时负责把各库版本号写进 TATOTERM_*_VERSION_STR 变量，给关于页用。
#
# Linux 这一侧的行为跟平台分流之前**逐字一致**——全部走 pkg-config，
# 不引入任何新依赖、不改任何查找顺序。Windows 侧的取法与理由见
# docs/PORTING_WINDOWS.md。

# tatoterm_wrap_dep(<短名> <要链的目标/库...>)
#
# 建一个 INTERFACE 目标 tatoterm_<短名> 并起别名 tatoterm::<短名>。
#
# 为什么不直接 add_library(tatoterm::x ALIAS PkgConfig::LIBSSH)：给**导入目标**
# 起别名要求它是 GLOBAL 的，而 pkg_check_modules()/find_package() 造出来的
# PkgConfig::*、Qt6Keychain::* 默认都不是；CMake 3.18 起才允许给非 GLOBAL 的
# 导入目标起目录作用域的别名，而本项目声明的最低版本是 3.16。包一层 INTERFACE
# 目标在所有版本上都成立，转发语义也完全一样。
function(tatoterm_wrap_dep name)
    add_library(tatoterm_${name} INTERFACE)
    target_link_libraries(tatoterm_${name} INTERFACE ${ARGN})
    add_library(tatoterm::${name} ALIAS tatoterm_${name})
endfunction()

# ---------------------------------------------------------------------------
# 协议开关
# ---------------------------------------------------------------------------
# 三个远程桌面协议做成可开关，不是为了给用户裁剪功能，是移植期的工程需要：
# Windows 上 SPICE/VNC 的依赖各自有独立的获取路径，谁先通谁后通不确定，
# 而主程序 + 终端 + SSH 这条主线不该被它们卡住。三个协议跟主程序的耦合本来
# 就很浅(只有 app/sessionwindow.cpp 的会话工厂和设置页各一处)，代价很小。
#
# 默认全开：Linux 的完整构建和以前一模一样，不会因为这次改动少编东西。
option(TATOTERM_WITH_SPICE "编入 SPICE 远程桌面支持" ON)
option(TATOTERM_WITH_VNC   "编入 VNC 远程桌面支持"   ON)
option(TATOTERM_WITH_RDP   "编入 RDP 远程桌面支持"   ON)

# ---------------------------------------------------------------------------
# 两个平台都一样的部分
# ---------------------------------------------------------------------------
# 升级包的 Ed25519 验签（update/updateinstaller.cpp）。libssh 本来就链着
# libcrypto，这不是新引入的依赖，只是现在我们自己也直接用它。
find_package(OpenSSL REQUIRED)

if(UNIX AND NOT APPLE)
    # -----------------------------------------------------------------------
    # Linux：全部走 pkg-config，跟移植之前完全一致
    # -----------------------------------------------------------------------
    find_package(Qt6Keychain REQUIRED)
    tatoterm_wrap_dep(keychain Qt6Keychain::Qt6Keychain)
    set(TATOTERM_QTKEYCHAIN_VERSION_STR "${Qt6Keychain_VERSION}")

    find_package(PkgConfig REQUIRED)

    # libssh——SSH 会话和 SFTP 面板共用一条连接，见 src/ssh/sshworker.h 顶部
    # 说明。需要 0.11+：SSH_OPTIONS_PROXYJUMP(原生跳板机)是那一版加的。
    pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.11)
    tatoterm_wrap_dep(libssh PkgConfig::LIBSSH)
    set(TATOTERM_LIBSSH_VERSION_STR "${LIBSSH_VERSION}")

    if(TATOTERM_WITH_SPICE)
        pkg_check_modules(SPICE_CLIENT_GLIB REQUIRED IMPORTED_TARGET spice-client-glib-2.0)
        tatoterm_wrap_dep(spice PkgConfig::SPICE_CLIENT_GLIB)
        set(TATOTERM_SPICE_VERSION_STR "${SPICE_CLIENT_GLIB_VERSION}")
    endif()

    if(TATOTERM_WITH_VNC)
        pkg_check_modules(VNCCLIENT REQUIRED IMPORTED_TARGET libvncclient)
        tatoterm_wrap_dep(vnc PkgConfig::VNCCLIENT)
        set(TATOTERM_VNC_VERSION_STR "${VNCCLIENT_VERSION}")
    endif()

    if(TATOTERM_WITH_RDP)
        pkg_check_modules(FREERDP REQUIRED IMPORTED_TARGET freerdp3)
        pkg_check_modules(FREERDP_CLIENT REQUIRED IMPORTED_TARGET freerdp-client3)
        pkg_check_modules(WINPR REQUIRED IMPORTED_TARGET winpr3)
        tatoterm_wrap_dep(freerdp PkgConfig::FREERDP PkgConfig::FREERDP_CLIENT PkgConfig::WINPR)
        set(TATOTERM_FREERDP_VERSION_STR "${FREERDP_VERSION}")
    endif()

    # 中文字体宽度规范化(src/style/cjkfontnormalizer.cpp)要用 fontconfig 定位
    # 用户选中的那款字体文件在磁盘上的位置。Qt 在 Linux 上本来就依赖
    # fontconfig，但**开发包**(libfontconfig-dev)不一定装了，所以这里是可选
    # 依赖：找不到就加不了 TATOTERM_HAVE_FONTCONFIG，那份逻辑自动跳过，行为
    # 退回"Qt 会把压缩体中文字体横向拉伸"的老样子，不让整个项目编不过。
    pkg_check_modules(FONTCONFIG IMPORTED_TARGET fontconfig)
    if(FONTCONFIG_FOUND)
        tatoterm_wrap_dep(fontconfig PkgConfig::FONTCONFIG)
    endif()

elseif(APPLE)
    # -----------------------------------------------------------------------
    # macOS：依赖全部来自 Homebrew（CI 里 brew install），qtkeychain 没有能在
    # 这里复用的公式（Homebrew 的 qtkeychain 可能链的是 Qt5），由 CI 用源码
    # 对着同一份 Qt6 编一个，再通过 CMAKE_PREFIX_PATH 指过来。
    #
    # SPICE（spice-gtk）在 macOS 上没有可用的预编译包，先明确不支持；RDP/VNC
    # 的客户端库 Homebrew 都有。
    # -----------------------------------------------------------------------
    find_package(Qt6Keychain REQUIRED)
    tatoterm_wrap_dep(keychain Qt6Keychain::Qt6Keychain)
    set(TATOTERM_QTKEYCHAIN_VERSION_STR "${Qt6Keychain_VERSION}")

    find_package(PkgConfig REQUIRED)

    pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.11)
    tatoterm_wrap_dep(libssh PkgConfig::LIBSSH)
    set(TATOTERM_LIBSSH_VERSION_STR "${LIBSSH_VERSION}")

    if(TATOTERM_WITH_SPICE)
        message(FATAL_ERROR
            "macOS 构建暂不支持 SPICE（spice-gtk 没有可用的 macOS 包）。\n"
            "配置时加 -DTATOTERM_WITH_SPICE=OFF。")
    endif()

    if(TATOTERM_WITH_VNC)
        pkg_check_modules(VNC REQUIRED IMPORTED_TARGET libvncclient)
        tatoterm_wrap_dep(vnc PkgConfig::VNC)
        set(TATOTERM_VNC_VERSION_STR "${VNC_VERSION}")
    endif()

    if(TATOTERM_WITH_RDP)
        # Homebrew 的 freerdp 装出来的 config 文件名跟 Windows 一样，按 config
        # 文件名 find_package（理由见 Windows 分支里那段注释）。
        find_package(FreeRDP CONFIG REQUIRED)
        find_package(FreeRDP-Client CONFIG REQUIRED)
        find_package(WinPR CONFIG REQUIRED)
        tatoterm_wrap_dep(freerdp freerdp freerdp-client winpr)
        set(TATOTERM_FREERDP_VERSION_STR "${FreeRDP_VERSION}")
    endif()

    find_package(Fontconfig QUIET)
    if(Fontconfig_FOUND)
        tatoterm_wrap_dep(fontconfig Fontconfig::Fontconfig)
    endif()

elseif(WIN32)
    # -----------------------------------------------------------------------
    # Windows：没有 pkg-config，各依赖来源不同，逐个说明
    # -----------------------------------------------------------------------
    include(${CMAKE_CURRENT_LIST_DIR}/WindowsImportLib.cmake)

    # qtkeychain：**不能用 vcpkg 的 qtkeychain-qt6**。那个 port 依赖 vcpkg 的
    # qtbase/qttools，会从源码编出一整套跟 D:/Qt 无关的 Qt6，两套 Qt 混链必炸。
    # 正确做法是拿 qtkeychain 源码对着本机这份 Qt 自己编一份，再用
    # -DQt6Keychain_DIR=<前缀>/lib/cmake/Qt6Keychain 指过来。
    # Windows 后端走 Credential Manager，src/core/credentialstore.cpp 不用改。
    find_package(Qt6Keychain REQUIRED)
    tatoterm_wrap_dep(keychain Qt6Keychain::Qt6Keychain)
    set(TATOTERM_QTKEYCHAIN_VERSION_STR "${Qt6Keychain_VERSION}")

    # libssh：vcpkg(x64-windows)。只依赖 openssl，链路干净。
    find_package(libssh CONFIG REQUIRED)
    tatoterm_wrap_dep(libssh ssh)
    set(TATOTERM_LIBSSH_VERSION_STR "${libssh_VERSION}")

    if(TATOTERM_WITH_SPICE)
        # SPICE 这条链 vcpkg 整个没有(spice/usbredir/celt 都搜不到)，官方的
        # Windows 构建就是 MSYS2。取 **ucrt64** 而不是 mingw64：后者是 MSVCRT，
        # 跟 MSVC 的 UCRT 混用会在 FILE*、跨堆 malloc/free 上出事；ucrt64 和
        # 本机 Qt(msvc2022_64)链的是同一个 UCRT，实测编译/链接/运行三关全过。
        # spice-client-glib 是纯 C 接口、内存全由 GObject 自己管，不存在跨
        # DLL 边界的所有权转移——这是这个混搭成立的前提，别往里加 C++ 库。
        set(TATOTERM_MSYS2_UCRT64 "D:/dev/msys64/ucrt64"
            CACHE PATH "MSYS2 ucrt64 目录（提供 spice-client-glib）")
        if(NOT EXISTS "${TATOTERM_MSYS2_UCRT64}/include/spice-client-glib-2.0")
            message(FATAL_ERROR
                "TATOTERM_WITH_SPICE=ON 但找不到 spice-client-glib。\n"
                "需要 MSYS2 的 ucrt64 环境并安装 mingw-w64-ucrt-x86_64-spice-gtk，\n"
                "然后用 -DTATOTERM_MSYS2_UCRT64=<msys64>/ucrt64 指过来。\n"
                "详见 docs/PORTING_WINDOWS.md。\n"
                "只想先跳过 SPICE 的话：-DTATOTERM_WITH_SPICE=OFF")
        endif()

        find_program(TATOTERM_GENDEF gendef
            HINTS "${TATOTERM_MSYS2_UCRT64}/bin" NO_DEFAULT_PATH)

        # spice-client-glib 本身只导出 spice_* 那一组；g_object_set/get、
        # g_signal_connect_data、g_free 这些在 glib/gobject 两个 DLL 里，
        # src/spice/*.cpp 直接调用它们，所以三个都要导入库。
        set(_spice_libs "")
        foreach(_dll libspice-client-glib-2.0-8 libglib-2.0-0 libgobject-2.0-0)
            tatoterm_make_import_lib("${TATOTERM_MSYS2_UCRT64}/bin/${_dll}.dll" _lib)
            list(APPEND _spice_libs "${_lib}")
        endforeach()

        add_library(tatoterm_spice INTERFACE)
        target_include_directories(tatoterm_spice INTERFACE
            "${TATOTERM_MSYS2_UCRT64}/include/spice-client-glib-2.0"
            "${TATOTERM_MSYS2_UCRT64}/include/spice-1"
            "${TATOTERM_MSYS2_UCRT64}/include/glib-2.0"
            "${TATOTERM_MSYS2_UCRT64}/lib/glib-2.0/include"
            "${TATOTERM_MSYS2_UCRT64}/include/gio-win32-2.0")
        target_link_libraries(tatoterm_spice INTERFACE ${_spice_libs})
        add_library(tatoterm::spice ALIAS tatoterm_spice)

        # 版本号从 .pc 文件里抠——ucrt64 的 pkg-config 本身跑不起来(它的 .pc
        # 里 Requires 写了 gobject-introspection-1.0，那是构建期依赖、运行时
        # 包里没有)，所以不调 pkg-config，直接读文件。
        set(TATOTERM_SPICE_VERSION_STR "unknown")
        set(_pc "${TATOTERM_MSYS2_UCRT64}/lib/pkgconfig/spice-client-glib-2.0.pc")
        if(EXISTS "${_pc}")
            file(STRINGS "${_pc}" _ver REGEX "^Version:")
            string(REGEX REPLACE "^Version:[ \t]*" "" TATOTERM_SPICE_VERSION_STR "${_ver}")
        endif()
    endif()

    if(TATOTERM_WITH_VNC)
        # libvncclient：vcpkg 里**没有** libvncserver 这个 port(搜 vnc 零结果)。
        #
        # 取法是**用 MSVC 从源码编客户端静态库**，不是 MSYS2 的预编译包。MSYS2 那个
        # 包的 rfbconfig.h 是按 MinGW 环境生成的：打开了 HAVE_SYS_TIME_H /
        # HAVE_UNISTD_H / HAVE_LIBPTHREAD，于是 rfbclient.h 会 include MSVC 没有的
        # <sys/time.h>、<unistd.h>、<pthread.h>；而那几个头又跟 MinGW 自己的
        # stdio.h/windows.h 放在同一个 ucrt64/include 根目录下，整个目录加进 include
        # 路径会让 MSVC 拿到错误的系统头文件。源码用 MSVC 编时，rfbconfig.h 由
        # check_include_file() 实测生成，这几个开关自然关掉，线程走 Win32。
        #
        # 静态库本身不带依赖信息(上游 CMake 用的是普通变量而不是导入目标)，所以
        # zlib/jpeg/OpenSSL/ws2_32 要在这里自己链。jpeg 和 OpenSSL 链不链**看编出来的
        # rfbconfig.h**，不写死——库编的时候带了什么就链什么，两边不会对不上。
        # 构建步骤见 docs/PORTING_WINDOWS.md。
        set(TATOTERM_LIBVNC_PREFIX "D:/dev/deps/libvncserver" CACHE PATH "libvncclient 安装前缀")
        find_path(TATOTERM_VNC_INCLUDE_DIR rfb/rfbclient.h
            HINTS "${TATOTERM_LIBVNC_PREFIX}/include" NO_DEFAULT_PATH)
        find_library(TATOTERM_VNC_LIBRARY NAMES vncclient
            HINTS "${TATOTERM_LIBVNC_PREFIX}/lib" NO_DEFAULT_PATH)
        if(NOT TATOTERM_VNC_INCLUDE_DIR OR NOT TATOTERM_VNC_LIBRARY)
            message(FATAL_ERROR
                "TATOTERM_WITH_VNC=ON 但在 ${TATOTERM_LIBVNC_PREFIX} 下找不到 libvncclient。\n"
                "vcpkg 没有这个 port，需要用 MSVC 从源码编客户端静态库，步骤见\n"
                "docs/PORTING_WINDOWS.md，再用 -DTATOTERM_LIBVNC_PREFIX=<前缀> 指过来。\n"
                "只想先跳过 VNC 的话：-DTATOTERM_WITH_VNC=OFF")
        endif()

        set(_vnc_config "${TATOTERM_VNC_INCLUDE_DIR}/rfb/rfbconfig.h")
        file(STRINGS "${_vnc_config}" _vnc_have_jpeg REGEX "^#define LIBVNCSERVER_HAVE_LIBJPEG")
        file(STRINGS "${_vnc_config}" _vnc_have_ssl REGEX "^#define LIBVNCSERVER_HAVE_LIBSSL")
        file(STRINGS "${_vnc_config}" _vnc_have_zlib REGEX "^#define LIBVNCSERVER_HAVE_LIBZ")

        tatoterm_wrap_dep(vnc "${TATOTERM_VNC_LIBRARY}" ws2_32)
        target_include_directories(tatoterm_vnc INTERFACE "${TATOTERM_VNC_INCLUDE_DIR}")
        if(_vnc_have_zlib)
            # rfbproto.h 在 HAVE_LIBZ 时会 include <zlib.h>，头文件也要能找到。
            find_package(ZLIB REQUIRED)
            target_link_libraries(tatoterm_vnc INTERFACE ZLIB::ZLIB)
        endif()
        if(_vnc_have_jpeg)
            find_package(JPEG REQUIRED)
            target_link_libraries(tatoterm_vnc INTERFACE JPEG::JPEG)
        endif()
        if(_vnc_have_ssl)
            target_link_libraries(tatoterm_vnc INTERFACE OpenSSL::SSL OpenSSL::Crypto)
        endif()

        set(TATOTERM_VNC_VERSION_STR "unknown")
        file(STRINGS "${_vnc_config}" _vnc_ver REGEX "^#define LIBVNCSERVER_(PACKAGE_)?VERSION[ \t]+\"")
        if(_vnc_ver)
            list(GET _vnc_ver 0 _vnc_ver)
            string(REGEX REPLACE ".*\"([^\"]*)\".*" "\\1" TATOTERM_VNC_VERSION_STR "${_vnc_ver}")
        endif()
    endif()

    if(TATOTERM_WITH_RDP)
        # FreeRDP：vcpkg 的 freerdp[client]。Linux 上分开的三个 .pc
        # (freerdp3 / freerdp-client3 / winpr3) 在这里是同一个 port 装出来的三个
        # CMake 包。
        #
        # **包名要按 config 文件名写，不是按目录名**：装出来的目录叫 share/freerdp、
        # share/freerdp-client3、share/winpr3，里面的文件却是 FreeRDPConfig.cmake、
        # FreeRDP-ClientConfig.cmake、WinPRConfig.cmake。find_package(<名字>) 找的是
        # <名字>Config.cmake，目录只按 "<名字>*" 模式去匹配，所以 FreeRDP-Client
        # 能找到 freerdp-client3 目录，反过来写 freerdp-client3 就找不到文件。
        find_package(FreeRDP CONFIG REQUIRED)
        find_package(FreeRDP-Client CONFIG REQUIRED)
        find_package(WinPR CONFIG REQUIRED)
        tatoterm_wrap_dep(freerdp freerdp freerdp-client winpr)
        set(TATOTERM_FREERDP_VERSION_STR "${FreeRDP_VERSION}")
    endif()

    # fontconfig：vcpkg 有(2.17.1)。跟 Linux 一样是可选依赖，缺了只是中文
    # 压缩体字体不做宽度规范化，不影响构建。
    find_package(Fontconfig QUIET)
    if(Fontconfig_FOUND)
        tatoterm_wrap_dep(fontconfig Fontconfig::Fontconfig)
    endif()

else()
    message(FATAL_ERROR "尚未支持的平台：${CMAKE_SYSTEM_NAME}")
endif()

# 关于页的版本表对"没编进来"的协议要显示成"未编入"而不是空字符串，这里统一
# 兜底，省得 C++ 那边对每个宏都判一次空。
foreach(_v SPICE VNC FREERDP)
    if(NOT DEFINED TATOTERM_${_v}_VERSION_STR)
        set(TATOTERM_${_v}_VERSION_STR "未编入")
    endif()
endforeach()
