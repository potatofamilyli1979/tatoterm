# cmake/InstallWindows.cmake
#
# Windows 的 install() 规则——`cmake --install build-win --prefix <目录>` 产出一个
# 拷到别的机器上就能直接运行的 TatoTerm 目录。便携版 zip(以及以后的安装器)都从这个
# 目录打。跟 Linux 的 cmake/Install.cmake 同一个原则：**哪些文件会进包只有这一份真相**，
# 打包脚本(packaging/windows/package.ps1)里不手工拷任何文件。
#
# 目录布局(平铺在前缀根目录下；Qt 与 GStreamer 都按 exe 所在目录找插件，见 main.cpp)：
#   tatoterm.exe、全部依赖 DLL、MSVC 运行库(app-local)
#   platforms/ styles/ imageformats/ iconengines/ sqldrivers/ tls/ networkinformation/   Qt 插件
#   translations/qtbase_zh_CN.qm、qtbase_zh_TW.qm                                        Qt 自带控件翻译
#   gstreamer-1.0/                                                                         SPICE 远程音频插件(开 SPICE 时)
#   licenses/                                                                              随包字体的 OFL 许可
#
# **不用 windeployqt**：它按文件名判断 Qt 模块，凡是 qt6 开头的 DLL 都去 Qt 的 bin 里找，
# qt6keychain.dll 正好撞上，直接报错退出；绕过去之后又漏拷 SQLite 驱动和它被喂进去的
# DLL 本身(docs/PORTING_WINDOWS.md 第 8 节)。插件就这么几个，这里直接按清单装，清单跟
# 实测能用的开发目录(build-win)逐个对过。
#
# 第三方 DLL(Qt 模块、vcpkg 的 libssh/OpenSSL/FreeRDP、qtkeychain、MSYS2 的 spice-gtk
# 那一串)不写清单，安装时用 file(GET_RUNTIME_DEPENDENCIES) 从 exe 和上面装进去的插件
# 出发现算闭包：清单写死的话，哪天 vcpkg/MSYS2 升级多了一个依赖，包里就少一个 DLL，
# 而且在装了开发环境的机器上(PATH 里有这些目录)还测不出来。

# ---------------------------------------------------------------------------
# 程序本体、许可
# ---------------------------------------------------------------------------

install(TARGETS tatoterm RUNTIME DESTINATION .)

# SIL OFL 1.1 要求分发字体时带上版权声明和许可全文(同 Linux 的 doc 目录)。
install(FILES ${CMAKE_SOURCE_DIR}/assets/fonts/OFL.txt
              ${CMAKE_SOURCE_DIR}/assets/fonts/OFL-GlowSans.txt
              ${CMAKE_SOURCE_DIR}/assets/fonts/OFL-IBMPlexMono.txt
        DESTINATION licenses)
foreach(_license LICENSE LICENSE.txt COPYING)
    if(EXISTS "${CMAKE_SOURCE_DIR}/${_license}")
        install(FILES "${CMAKE_SOURCE_DIR}/${_license}" DESTINATION licenses)
    endif()
endforeach()

# ---------------------------------------------------------------------------
# MSVC 运行库(app-local)
# ---------------------------------------------------------------------------
# 不依赖目标机器装过 VC++ 运行库。没用 InstallRequiredSystemLibraries：CMake 3.30 还不
# 认识 VS 18 的工具集版本，找不到 redist 目录时只会静默什么都不装。这里从编译器所在的
# VC 目录直接找 Redist/MSVC/<版本>/x64/Microsoft.VC*.CRT，取版本号最大的那份。
# UCRT(api-ms-win-crt-*)是 Windows 10 起系统自带的，不用带。
get_filename_component(_tatoterm_vc_dir "${CMAKE_CXX_COMPILER}" DIRECTORY) # .../bin/Hostx64/x64
get_filename_component(_tatoterm_vc_dir "${_tatoterm_vc_dir}/../../../../../.." ABSOLUTE) # .../VC
file(GLOB _tatoterm_crt_dirs LIST_DIRECTORIES true "${_tatoterm_vc_dir}/Redist/MSVC/*/x64/Microsoft.VC*.CRT")
set(_tatoterm_crt_dir "")
if(_tatoterm_crt_dirs)
    list(SORT _tatoterm_crt_dirs COMPARE NATURAL ORDER DESCENDING)
    list(GET _tatoterm_crt_dirs 0 _tatoterm_crt_dir)
endif()
if(NOT _tatoterm_crt_dir OR NOT IS_DIRECTORY "${_tatoterm_crt_dir}")
    message(WARNING "没找到 MSVC 运行库的 redist 目录(${_tatoterm_vc_dir}/Redist/MSVC)，"
                    "安装目录里不会带 vcruntime140.dll 等，目标机器需要自己装 VC++ 运行库")
else()
    # vccorlib140 是 C++/CX 用的，不带。
    file(GLOB _tatoterm_crt_dlls "${_tatoterm_crt_dir}/msvcp140*.dll" "${_tatoterm_crt_dir}/vcruntime140*.dll"
                                 "${_tatoterm_crt_dir}/concrt140.dll")
    install(FILES ${_tatoterm_crt_dlls} DESTINATION .)
endif()

# ---------------------------------------------------------------------------
# Qt 插件与翻译
# ---------------------------------------------------------------------------

set(_tatoterm_qt_plugin_dir "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
set(_tatoterm_qt_plugins
    platforms/qwindows.dll
    styles/qmodernwindowsstyle.dll
    # 资源里有 12 个 SVG 图标，qsvg/qsvgicon 不能省；头像等用到 jpeg/ico/gif。
    imageformats/qsvg.dll
    imageformats/qico.dll
    imageformats/qjpeg.dll
    imageformats/qgif.dll
    iconengines/qsvgicon.dll
    # 连接/知识库都在 SQLite 里，少了这个启动就打不开数据库。
    sqldrivers/qsqlite.dll
    # QNetworkAccessManager 的 HTTPS(同步/检查更新)走 Windows 自带的 Schannel。
    tls/qschannelbackend.dll
    tls/qcertonlybackend.dll
    networkinformation/qnetworklistmanager.dll
)
foreach(_plugin IN LISTS _tatoterm_qt_plugins)
    get_filename_component(_subdir "${_plugin}" DIRECTORY)
    install(FILES "${_tatoterm_qt_plugin_dir}/${_plugin}" DESTINATION "${_subdir}")
endforeach()

# 确认框"是/否"、文件对话框这些 Qt 自带控件的翻译，core/translator.cpp 在 exe 旁的
# translations/ 下找 qtbase_<code>.qm。英文不需要翻译文件。
install(FILES "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_zh_CN.qm"
              "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_zh_TW.qm"
        DESTINATION translations)

# ---------------------------------------------------------------------------
# GStreamer 插件(SPICE 远程音频)
# ---------------------------------------------------------------------------
# main.cpp 在 Windows + SPICE 下把 GST_PLUGIN_SYSTEM_PATH_1_0 指到 exe 旁的 gstreamer-1.0/。
# 只带 spice-gtk 实际用到的元素所在的插件；autodetect/directsound/jpeg/vpx 来自
# mingw-w64-ucrt-x86_64-gst-plugins-good，没装那个包时跳过并提示(远程音频不可用)。
if(TATOTERM_WITH_SPICE)
    set(_tatoterm_gst_dir "${TATOTERM_MSYS2_UCRT64}/lib/gstreamer-1.0")
    foreach(_gst IN ITEMS app audioconvert audioresample autodetect coreelements directsound jpeg playback
                          typefindfunctions videoconvertscale volume vpx)
        set(_gst_file "${_tatoterm_gst_dir}/libgst${_gst}.dll")
        if(EXISTS "${_gst_file}")
            install(FILES "${_gst_file}" DESTINATION gstreamer-1.0)
        else()
            message(WARNING "GStreamer 插件缺失，不会打进包里(SPICE 远程音频可能不可用): ${_gst_file}")
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# UsbDk 驱动安装包(SPICE USB 重定向，安装器里的可选组件)
# ---------------------------------------------------------------------------
# **不装进 exe 目录、也不随程序运行**：只是把 MSI 摊在 usbdk/ 里，安装器
# (packaging/windows/tatoterm.iss)在用户勾选「安装 UsbDk」时把它投到 {tmp} 再调 msiexec。
# 便携版 zip 里也会带一份，方便用户自己手动装。见 packaging/windows/thirdparty/README.md。
if(TATOTERM_WITH_SPICE)
    set(_tatoterm_usbdk_msi "${CMAKE_SOURCE_DIR}/packaging/windows/thirdparty/UsbDk_1.0.22_x64.msi")
    if(EXISTS "${_tatoterm_usbdk_msi}")
        install(FILES "${_tatoterm_usbdk_msi}" DESTINATION usbdk)
    else()
        message(WARNING "没有找到 UsbDk 安装包，安装器的「UsbDk」可选组件会缺失: ${_tatoterm_usbdk_msi}")
    endif()
endif()

# ---------------------------------------------------------------------------
# OpenSSL legacy provider(RDP 的 NLA/CredSSP 要 NTLM，NTLM 要 MD4)
# ---------------------------------------------------------------------------
# OpenSSL 3 把 MD4 挪进了 legacy provider，而 vcpkg 的 libcrypto 把 provider 编成了
# 独立模块(bin/legacy.dll)，不像 Linux 发行版那样装到系统目录。不带它的话，
# RDP 连只接受 NLA 的服务器会报 "no md4 support available"，认证必然失败。
# OpenSSL 不会从 exe 所在目录自动找模块，main.cpp 里把 OPENSSL_MODULES 指到
# exe 旁的 ossl-modules/。
foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
    if(EXISTS "${_prefix}/bin/legacy.dll")
        install(FILES "${_prefix}/bin/legacy.dll" DESTINATION ossl-modules)
        set(_tatoterm_ossl_legacy "${_prefix}/bin/legacy.dll")
    endif()
endforeach()
if(NOT _tatoterm_ossl_legacy)
    message(WARNING "没找到 OpenSSL legacy.dll：这个构建的 RDP NLA 认证会失败")
endif()

# ---------------------------------------------------------------------------
# 依赖 DLL 闭包(安装时现算)
# ---------------------------------------------------------------------------
# 搜索目录的**顺序有讲究**：Qt、vcpkg、qtkeychain(CMAKE_PREFIX_PATH 里各自的 bin)在前，
# MSYS2 ucrt64/bin 在最后。两边有同名 DLL(libcrypto-3-x64.dll / libssl-3-x64.dll)，
# 包里只能留一份——用 vcpkg 那份，spice-gtk 导入的 OpenSSL 符号在它里面都有(核对过，
# 见 docs/PORTING_WINDOWS.md 第 6 节)。CMake 报成"冲突"时也按这个顺序挑。
set(_tatoterm_dep_dirs "")
foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
    if(IS_DIRECTORY "${_prefix}/bin")
        list(APPEND _tatoterm_dep_dirs "${_prefix}/bin")
    endif()
endforeach()
if(TATOTERM_WITH_SPICE)
    list(APPEND _tatoterm_dep_dirs "${TATOTERM_MSYS2_UCRT64}/bin")
endif()

# 解析 PE 导入表用 MSVC 自带的 dumpbin(跟 link.exe 在同一个目录)。写成绝对路径，
# 这样 cmake --install 不需要在 vcvars 环境里跑。
get_filename_component(_tatoterm_msvc_bin "${CMAKE_LINKER}" DIRECTORY)
set(_tatoterm_dumpbin "${_tatoterm_msvc_bin}/dumpbin.exe")
if(NOT EXISTS "${_tatoterm_dumpbin}")
    message(FATAL_ERROR "安装规则需要 dumpbin.exe 来收集依赖 DLL，没找到: ${_tatoterm_dumpbin}")
endif()

install(CODE "
set(_tatoterm_dep_dirs \"${_tatoterm_dep_dirs}\")
set(_tatoterm_dumpbin \"${_tatoterm_dumpbin}\")
")
install(CODE [[
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL "dumpbin")
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${_tatoterm_dumpbin}")

# 从 exe 和前面装进去的所有插件出发(插件自己也有依赖，比如 libgstvpx 要 libvpx-1.dll)。
file(GLOB_RECURSE _tatoterm_modules "${CMAKE_INSTALL_PREFIX}/*.dll")
file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${CMAKE_INSTALL_PREFIX}/tatoterm.exe"
    MODULES ${_tatoterm_modules}
    RESOLVED_DEPENDENCIES_VAR _tatoterm_resolved
    UNRESOLVED_DEPENDENCIES_VAR _tatoterm_unresolved
    CONFLICTING_DEPENDENCIES_PREFIX _tatoterm_conflict
    DIRECTORIES ${_tatoterm_dep_dirs}
    PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
    # 系统 DLL(kernel32/user32/ws2_32……)一律不带。
    POST_EXCLUDE_REGEXES "^[A-Za-z]:[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]"
)

# 同名不同路径：按搜索目录的顺序挑第一个(即 vcpkg 优先于 MSYS2)。
foreach(_name IN LISTS _tatoterm_conflict_FILENAMES)
    set(_chosen "")
    foreach(_dir IN LISTS _tatoterm_dep_dirs)
        string(TOLOWER "${_dir}" _dir_lc)
        foreach(_candidate IN LISTS _tatoterm_conflict_${_name})
            file(TO_CMAKE_PATH "${_candidate}" _candidate_lc)
            string(TOLOWER "${_candidate_lc}" _candidate_lc)
            if(NOT _chosen AND _candidate_lc MATCHES "^${_dir_lc}/")
                set(_chosen "${_candidate}")
            endif()
        endforeach()
    endforeach()
    if(NOT _chosen)
        list(GET _tatoterm_conflict_${_name} 0 _chosen)
    endif()
    message(STATUS "依赖同名冲突 ${_name}: 选用 ${_chosen}")
    list(APPEND _tatoterm_resolved "${_chosen}")
endforeach()

# 已经在安装目录里的(插件、运行库)不重复拷。
string(TOLOWER "${CMAKE_INSTALL_PREFIX}" _prefix_lc)
set(_tatoterm_to_copy "")
foreach(_dll IN LISTS _tatoterm_resolved)
    file(TO_CMAKE_PATH "${_dll}" _dll)
    string(TOLOWER "${_dll}" _dll_lc)
    if(NOT _dll_lc MATCHES "^${_prefix_lc}/")
        list(APPEND _tatoterm_to_copy "${_dll}")
    endif()
endforeach()
list(REMOVE_DUPLICATES _tatoterm_to_copy)
list(LENGTH _tatoterm_to_copy _count)
message(STATUS "依赖 DLL: ${_count} 个")
file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}" TYPE SHARED_LIBRARY FILES ${_tatoterm_to_copy})

# 解析不到的：系统目录里确实有的(比如 PATH 里没有 System32 时的 kernel32)不算问题，
# 剩下的才是真缺——直接失败，不打一个到了别的机器上起不来的包。
set(_missing "")
foreach(_name IN LISTS _tatoterm_unresolved)
    if(NOT EXISTS "$ENV{SystemRoot}/System32/${_name}")
        list(APPEND _missing "${_name}")
    endif()
endforeach()
if(_missing)
    message(FATAL_ERROR "有依赖 DLL 找不到，包不完整: ${_missing}")
endif()
]])
