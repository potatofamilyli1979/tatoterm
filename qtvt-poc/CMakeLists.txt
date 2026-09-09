cmake_minimum_required(VERSION 3.19)
project(qtvt_poc LANGUAGES CXX C)

# 独立于 tatoterm 主程序的验证性原型，不接入主 CMakeLists.txt——目的是先在
# Linux 上验证"ptyqt(跨平台 PTY 抽象) + libvterm(VT100 解析) + 自己的 Qt6
# QWidget 渲染层"这条组合路线能不能跑通，能跑通了再挪 Windows/macOS 后端，
# 见 docs/ARCHITECTURE.md 第 8 节。成功之后再考虑要不要、怎么接回主程序，
# 不是这一步就要做的事。

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test)

# libvterm——照抄 KodoTerm(https://github.com/diegoiast/KodoTerm)已经验证过
# 能用的办法：FetchContent 从 neovim 维护的 fork 拉源码，手动列 .c 编译成静态库
# (上游没有自己的 CMakeLists.txt)。
include(FetchContent)
FetchContent_Declare(
  libvterm
  GIT_REPOSITORY https://github.com/neovim/libvterm.git
  GIT_TAG nvim
)
FetchContent_MakeAvailable(libvterm)

file(GLOB VTERM_SOURCES "${libvterm_SOURCE_DIR}/src/*.c")
add_library(vterm STATIC ${VTERM_SOURCES})
target_include_directories(vterm PUBLIC
    "${libvterm_SOURCE_DIR}/include"
    "${libvterm_SOURCE_DIR}/src"
)

# ptyqt——只挑了跟 PTY 本身相关的几个源文件直接拷进 third_party/ptyqt/，不用
# 它自己那份写死 Qt5 + 一堆不相关依赖(OpenSSL/BZip2/PCRE2)的 CMakeLists.txt，
# 见 third_party/ptyqt/VENDORED.md 的说明。这一轮只编 Unix 后端。
add_library(ptyqt STATIC
    third_party/ptyqt/ptyqt.cpp
    third_party/ptyqt/ptyqt.h
    third_party/ptyqt/iptyprocess.h
    third_party/ptyqt/unixptyprocess.cpp
    third_party/ptyqt/unixptyprocess.h
)
target_include_directories(ptyqt PUBLIC third_party/ptyqt)
target_link_libraries(ptyqt PUBLIC Qt6::Core)

add_executable(qtvt_poc
    src/main.cpp
    src/termwidget.h
    src/termwidget.cpp
)
target_link_libraries(qtvt_poc PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets vterm ptyqt)

# 自动化验证用的可执行文件(QTest 合成按键 + 程序化断言屏幕内容 + 截图)，不是
# 产品的一部分，只用来在没有人盯着屏幕的情况下证明这条管线真的工作，见
# src/test_main.cpp 顶部注释。
add_executable(qtvt_poc_test
    src/test_main.cpp
    src/termwidget.h
    src/termwidget.cpp
)
target_link_libraries(qtvt_poc_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test vterm ptyqt)

# 主程序 src/terminal/experimental/termwidget.cpp 补齐标准终端功能(IME/选区/
# 回滚/配色/标题等)这一轮的回归测试——不是另建一份 poc 专属拷贝去同步(那样
# 会有"poc 版本没跟上主程序改动"的风险，之前 Tab/性能那两个 bug 就是这么同步
# 过一次，这次改动量大得多，同步成本不值得)，直接引用主程序源码树里的真实
# 文件，保证测的就是实际在用的那份实现。ptyqt 单独建一个 target 而不是复用
# 上面那个 ptyqt——上面那个指向的是 third_party/ptyqt/(旧的独立 vendored
# 拷贝)，跟主程序 src/terminal/experimental/ptyqt/ 是两份不同路径下的文件，
# 主程序 termwidget.cpp 里 #include 的是后者的路径，不能混用。
add_library(ptyqt_main STATIC
    ../src/terminal/experimental/ptyqt/ptyqt.cpp
    ../src/terminal/experimental/ptyqt/unixptyprocess.cpp
)
target_include_directories(ptyqt_main PUBLIC ../src/terminal/experimental/ptyqt)
target_link_libraries(ptyqt_main PUBLIC Qt6::Core)

add_executable(regress_test
    ../src/terminal/experimental/termwidget.cpp
    ../src/app/shortcutregistry.cpp
    ../src/terminal/terminalfontsettings.cpp
    src/regress_test_main.cpp
)
target_include_directories(regress_test PRIVATE ../src)
target_link_libraries(regress_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test vterm ptyqt_main)

# 上面那个 bug 的专项复现/回归测试,见 src/hang_test_main.cpp 顶部注释。单独一个
# target 而不是并进 regress_test——它要跑几十轮大输出、耗时几十秒,跟 regress_test
# 那种"每项几百毫秒"的节奏混在一起会把整体跑测时间拖得太长。
add_executable(hang_test
    ../src/terminal/experimental/termwidget.cpp
    ../src/app/shortcutregistry.cpp
    ../src/terminal/terminalfontsettings.cpp
    src/hang_test_main.cpp
)
target_include_directories(hang_test PRIVATE ../src)
target_link_libraries(hang_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test vterm ptyqt_main)

# pty 读取路径的吞吐基准,见 src/bench_main.cpp 顶部注释。
add_executable(bench
    ../src/terminal/experimental/termwidget.cpp
    ../src/app/shortcutregistry.cpp
    ../src/terminal/terminalfontsettings.cpp
    src/bench_main.cpp
)
target_include_directories(bench PRIVATE ../src)
target_link_libraries(bench PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test vterm ptyqt_main)
