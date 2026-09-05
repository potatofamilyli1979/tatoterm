cmake_minimum_required(VERSION 3.16)
project(cmcc_spice_poc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# 排查 "malloc(): corrupted top size" 那次崩溃时加的开关——glibc 自己报的
# "corrupted top size" 只能说明检测到堆损坏,不会告诉你损坏具体发生在
# 哪一行代码;AddressSanitizer 会在真正写越界的那一刻立刻报错并打出精确的
# 调用栈,比等 glibc 事后才发现、又不知道是谁写坏的有用得多。用法:
#   cmake .. -DENABLE_ASAN=ON && make
# 正常发布构建不要开(有明显的运行时开销),只在复现这类崩溃、需要定位
# 具体位置的时候临时开一下。
option(ENABLE_ASAN "Build with AddressSanitizer to pinpoint memory corruption" OFF)
if(ENABLE_ASAN)
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g -O0)
    add_link_options(-fsanitize=address)
endif()

# Qt Creator 直接用 CMakeLists.txt 打开这个工程即可(不需要 .pro 文件)。
find_package(Qt5 REQUIRED COMPONENTS Widgets Network)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SPICE_CLIENT_GLIB REQUIRED IMPORTED_TARGET spice-client-glib-2.0)
pkg_check_modules(AVCODEC REQUIRED IMPORTED_TARGET libavcodec)
pkg_check_modules(AVUTIL REQUIRED IMPORTED_TARGET libavutil)
pkg_check_modules(SWSCALE REQUIRED IMPORTED_TARGET libswscale)

add_executable(cmcc_spice_poc
    src/main.cpp
    src/spiceclient.h
    src/spiceclient.cpp
    src/spiceview.h
    src/spiceview.cpp
    src/videoclient.h
    src/videoclient.cpp
    src/h264videodecoder.h
    src/h264videodecoder.cpp
    src/mainwindow.h
    src/mainwindow.cpp
    src/titlebar.h
    src/titlebar.cpp
    src/actiontoolbar.h
    src/actiontoolbar.cpp
    src/fullscreenoverlay.h
    src/fullscreenoverlay.cpp
    src/usbredirectdialog.h
    src/usbredirectdialog.cpp
    src/sharedfolderdialog.h
    src/sharedfolderdialog.cpp
)

target_link_libraries(cmcc_spice_poc
    PRIVATE
        Qt5::Widgets
        Qt5::Network
        PkgConfig::SPICE_CLIENT_GLIB
        PkgConfig::AVCODEC
        PkgConfig::AVUTIL
        PkgConfig::SWSCALE
)

# GObject 的 "signals"/"emit" 之类不会跟 Qt 冲突,但保险起见仍然规定:
# 任何 #include <spice-client.h> / <glib-object.h> 的代码只能出现在 .cpp 里,
# 不能出现在被 moc 处理的头文件里(见 spiceclient.h 的说明)。
