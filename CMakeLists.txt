cmake_minimum_required(VERSION 3.16)
# 0.1.0：这是这个项目第一次给自己定版本号(Phase 6d 之前 project() 没写
# VERSION，about 页也没有真实版本号可显示)，仓库里也没有任何 tag/changelog
# 能推出"应该是几"，先给一个合理的起点，后面每次发布再按语义化版本递增。
# C：给 vterm 静态库用(libvterm 是纯 C 源码)——不声明这个语言，CMake 不会
# 报错，只会静默把 .c 源文件从目标里丢掉，链接 tatoterm 时才会冒出一堆
# vterm_* 符号未定义的错误，排查过一次，见 git log 里这一行的提交说明。
project(tatoterm VERSION 0.9.8 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# MSVC 必须显式 /utf-8。这不是"顺手加个保险"：本项目的注释和**界面字符串**
# 全是简体中文，而 MSVC 默认按系统代码页(简中机器上是 936)读源文件——UTF-8
# 的中文字节序列在 936 下会被拼成别的字符，实测后果有两层，都很难查：
#   1. 注释里某个字节跟行尾凑成一个合法 GBK 字符，把下一行整个吞掉（第一次
#      在 Windows 上编 SPICE 探针时，就是一条中文注释把后面的 #include 吃了，
#      症状是"所有类型都未声明"，看不出跟编码有关）；
#   2. 就算侥幸编过，中文字面量也被按 GBK 解释，界面全是乱码。
# GCC/Clang 默认就是 UTF-8，所以这条只给 MSVC。
if(MSVC)
    add_compile_options(/utf-8)
    # windows.h 的 min/max 宏会跟 std::min/std::max、以及 Qt 里的同名成员打架。
    # Qt 自己的头文件有防护，但一旦有第三方头文件先拉进 windows.h 就防不住。
    add_compile_definitions(NOMINMAX)
endif()

# WebSockets：团队远程协助的实时通道（docs/REMOTE_ASSIST.md）。Debian 上是
# qt6-websockets-dev，跟其它 Qt 模块一样是必需依赖——不加这个的话协助那一块
# 整个编不了，与其搞成可选特性，不如现在就要求上。
#
# DBus 只在 Linux 上要：全项目唯一的用户是 style/colorschemewatcher.cpp，
# 它查 xdg-desktop-portal 拿系统深浅色偏好(原因见那个文件顶部的注释)。
# Windows 上没有 portal 也没有 session bus，那边用 QStyleHints::colorScheme()，
# 该类的公开接口两个平台一致，theme.cpp 感知不到差别。
set(TATOTERM_QT_COMPONENTS Widgets Sql Network WebSockets LinguistTools)
if(UNIX AND NOT APPLE)
    list(APPEND TATOTERM_QT_COMPONENTS DBus)
endif()
find_package(Qt6 REQUIRED COMPONENTS ${TATOTERM_QT_COMPONENTS})

# 升级包签名公钥（base64，32 字节 raw），由 packaging/release/sign-release.py
# genkey 生成。**只是公钥**，不是秘密，可以写进构建脚本。留空 = 这份构建不做
# 程序内自动安装，升级窗口退回"用浏览器下载"——宁可麻烦一点，也不装一个没法
# 验证来源的可执行文件。发布构建：cmake -DTATOTERM_RELEASE_PUBKEY=<公钥> ...
set(TATOTERM_RELEASE_PUBKEY "" CACHE STRING "升级包 Ed25519 签名公钥（base64）")

# 第三方依赖(qtkeychain/libssh/SPICE/VNC/FreeRDP/fontconfig)按平台分流查找，
# 对外统一成 tatoterm::* 目标；三个远程桌面协议的开关也定义在那里。
include(cmake/Dependencies.cmake)

# qtvt-poc/ 独立原型里验证过管线能跑通(见那边的 README.md)，这里是"接进
# 主程序看看实际效果"这一步，见 docs/ARCHITECTURE.md 第 8 节。只给
# ExperimentalLocalSession(src/terminal/experimental/)用，不影响任何现有
# 那条已经在用的路，没有被这一步替换掉。
include(FetchContent)
FetchContent_Declare(
  libvterm
  GIT_REPOSITORY https://github.com/neovim/libvterm.git
  # 锁定到具体提交，不跟 nvim 分支头走：Linux 和 Windows 两台机器各自拉取时
  # 拿到的必须是同一份代码，否则"一边好一边坏"分不清是平台问题还是 libvterm
  # 自己变了。这个哈希就是此前 Linux 构建实际用的那个提交。升级时手动改。
  GIT_TAG 934bc2fbf21800ac3458a499df8820ca5fb45fd3
)
FetchContent_MakeAvailable(libvterm)
file(GLOB VTERM_SOURCES "${libvterm_SOURCE_DIR}/src/*.c")
add_library(vterm STATIC ${VTERM_SOURCES})
target_include_directories(vterm PUBLIC
    "${libvterm_SOURCE_DIR}/include"
    "${libvterm_SOURCE_DIR}/src"
)

# ptyqt——只挑了跟 PTY 本身相关的几个源文件直接拷进
# src/terminal/experimental/ptyqt/，不用它自己那份写死 Qt5 + 一堆不相关
# 依赖(OpenSSL/BZip2/PCRE2)的 CMakeLists.txt，见该目录下 VENDORED.md 的
# 说明。
#
# 后端按平台二选一，两边都实现 iptyprocess.h 那个接口：
#   Unix    —— posix_openpt/ptsname/forkpty 那一套
#   Windows —— ConPTY(CreatePseudoConsole，Win10 1809+)
# 当初把终端从 QTermWidget 换成 ptyqt + libvterm 自绘，图的就是这一步能换
# 后端——QTermWidget 把 openpty() 写死在实现里，根本没有这个位置可换。
# 见 src/terminal/terminalsessionbase.h 顶部的说明。
set(PTYQT_SOURCES
    src/terminal/experimental/ptyqt/ptyqt.cpp
    src/terminal/experimental/ptyqt/ptyqt.h
    src/terminal/experimental/ptyqt/iptyprocess.h
)
if(WIN32)
    list(APPEND PTYQT_SOURCES
        src/terminal/experimental/ptyqt/conptyprocess.cpp
        src/terminal/experimental/ptyqt/conptyprocess.h
    )
else()
    list(APPEND PTYQT_SOURCES
        src/terminal/experimental/ptyqt/unixptyprocess.cpp
        src/terminal/experimental/ptyqt/unixptyprocess.h
    )
endif()
add_library(ptyqt STATIC ${PTYQT_SOURCES})
target_include_directories(ptyqt PUBLIC src/terminal/experimental/ptyqt)
target_link_libraries(ptyqt PUBLIC Qt6::Core)

add_executable(tatoterm
    assets/fonts.qrc
    assets/icons.qrc
    assets/qss.qrc
    src/main.cpp
    src/ai/aiclient.h
    src/ai/aiclient.cpp
    src/ai/aipanel.h
    src/ai/aipanel.cpp
    src/ai/markdownrender.h
    src/ai/markdownrender.cpp
    src/style/theme.h
    src/style/theme.cpp
    src/style/cjkfontnormalizer.h
    src/style/cjkfontnormalizer.cpp
    src/style/colorschemewatcher.h
    src/style/colorschemewatcher.cpp
    src/style/osicons.h
    src/style/osicons.cpp
    src/core/logging.h
    src/core/localshell.h
    src/core/localshell.cpp
    src/core/serverurl.h
    src/update/releaseinfo.h
    src/update/updateinstaller.cpp
    src/update/updateinstaller.h
    src/update/updateservice.cpp
    src/update/updateservice.h
    src/core/logging.cpp
    src/core/connectionstate.h
    src/core/connectionstate.cpp
    src/core/sessionview.h
    src/core/sessionview.cpp
    src/core/connectionprofile.h
    src/core/connectionprofile.cpp
    src/core/hostfacts.h
    src/core/hostfacts.cpp
    src/core/monitorstats.h
    src/core/monitorstats.cpp
    src/core/monitorhistory.h
    src/core/monitorhistory.cpp
    src/core/monitoralerts.h
    src/core/monitoralerts.cpp
    src/core/deployplan.h
    src/core/deployplan.cpp
    src/core/deployscript.h
    src/core/deployscript.cpp
    src/core/deployai.h
    src/core/deployai.cpp
    src/core/aitools.h
    src/core/aitools.cpp
    src/core/sessionrecorder.h
    src/core/sessionrecorder.cpp
    src/core/teamsnippet.h
    src/core/teamsnippet.cpp
    src/core/recordingstore.h
    src/core/recordingstore.cpp
    src/core/profilestore.h
    src/core/profilestore.cpp
    src/core/credentialstore.h
    src/core/credentialstore.cpp
    src/assist/assistprotocol.h
    src/assist/assistprotocol.cpp
    src/assist/assistapi.h
    src/assist/assistapi.cpp
    src/assist/assistclient.h
    src/assist/assistclient.cpp
    src/assist/assisthost.h
    src/assist/assisthost.cpp
    src/assist/assistviewersession.h
    src/assist/assistviewersession.cpp
    src/assist/assistinvitecontroller.h
    src/assist/assistinvitecontroller.cpp
    src/assist/assistinvitedialog.h
    src/assist/assistinvitedialog.cpp
    src/assist/assistincomingdialog.h
    src/assist/assistincomingdialog.cpp
    src/core/proxyconfig.h
    src/core/proxyconfig.cpp
    src/core/tunnelrules.h
    src/core/tunnelrules.cpp
    src/core/snippet.h
    src/core/snippet.cpp
    src/core/snippetstore.h
    src/core/snippetstore.cpp
    src/core/proxydialer.h
    src/core/proxydialer.cpp
    src/core/syncclient.h
    src/core/syncclient.cpp
    src/core/truststore.h
    src/core/truststore.cpp
    src/core/translator.h
    src/core/translator.cpp
    src/core/terminalprompt.h
    src/core/terminalprompt.cpp
    src/terminal/terminalsessionbase.h
    src/terminal/terminalsessionbase.cpp
    src/terminal/terminalfontsettings.h
    src/terminal/terminalfontsettings.cpp
    src/terminal/localterminalsession.h
    src/terminal/localterminalsession.cpp
    src/terminal/sshsession.h
    src/ssh/sftpentry.h
    src/ssh/sftppanel.cpp
    src/ssh/sftppanel.h
    src/ssh/sftpresumejournal.cpp
    src/ssh/sftpresumejournal.h
    src/ssh/sftptransfer.h
    src/ssh/shellintegration.h
    src/ssh/sshconfigparser.h
    src/ssh/sshconfigparser.cpp
    src/ssh/sshkeymanager.h
    src/ssh/sshkeymanager.cpp
    src/ssh/sshconnectiontester.cpp
    src/ssh/sshconnectiontester.h
    src/ssh/sshjumpauth.cpp
    src/ssh/sshjumpauth.h
    src/ssh/sshworker.cpp
    src/ssh/sshworker.h
    src/ssh/sshagent.cpp
    src/ssh/sshagent.h
    src/ssh/tunneldialog.h
    src/ssh/tunneldialog.cpp
    src/ssh/tunnelmanager.h
    src/ssh/tunnelmanager.cpp
    src/terminal/sshsession.cpp
    src/terminal/experimental/termwidget.h
    src/terminal/experimental/termwidget.cpp
    src/remotedisplay/clipboardpolicy.h
    src/remotedisplay/remotedisplayview.h
    src/remotedisplay/remotedisplayview.cpp
    src/remotedisplay/floatingtoolbar.h
    src/remotedisplay/floatingtoolbar.cpp
    # 三个远程桌面协议各自的实现文件不在这里，见下面按 TATOTERM_WITH_* 分支的
    # target_sources()。rdpdesktopsize 是例外：它只依赖 Qt(分辨率模式的常量和
    # 候选列表)，设置页无论有没有编入 RDP 都要用，所以留在主列表里。
    src/rdp/rdpdesktopsize.h
    src/rdp/rdpdesktopsize.cpp
    src/connectionmanager/connectionmanagerview.h
    src/connectionmanager/connectionmanagerview.cpp
    src/connectionmanager/filterrow.h
    src/connectionmanager/filterrow.cpp
    src/connectionmanager/searchquery.h
    src/connectionmanager/searchquery.cpp
    src/connectionmanager/grouppanel.h
    src/connectionmanager/grouppanel.cpp
    src/connectionmanager/hostlistview.h
    src/connectionmanager/hostlistview.cpp
    src/connectionmanager/detailpanel.h
    src/connectionmanager/detailpanel.cpp
    src/connectionmanager/connectiondialog.h
    src/connectionmanager/connectiondialog.cpp
    src/connectionmanager/tunnelrulesdialog.h
    src/connectionmanager/tunnelrulesdialog.cpp
    src/connectionmanager/sshconfigimportdialog.h
    src/connectionmanager/sshconfigimportdialog.cpp
    src/connectionmanager/sshtestdialog.h
    src/connectionmanager/sshtestdialog.cpp
    src/app/commandpalette.h
    src/app/commandpalette.cpp
    src/app/snippetdialog.h
    src/app/snippetdialog.cpp
    src/app/snippetprompt.h
    src/app/snippetprompt.cpp
    src/app/monitorpanel.h
    src/app/monitorpanel.cpp
    src/app/sshparams.h
    src/app/sshparams.cpp
    src/app/batchrunner.h
    src/app/batchrunner.cpp
    src/app/batchrundialog.h
    src/app/batchrundialog.cpp
    src/app/deployrunner.h
    src/app/deployrunner.cpp
    src/app/deploydialog.h
    src/app/deploydialog.cpp
    src/app/deployaidialog.h
    src/app/deployaidialog.cpp
    src/app/hostkeydialog.h
    src/app/hostkeydialog.cpp
    src/app/recordingsdialog.h
    src/app/recordingsdialog.cpp
    src/app/teamsnippetsdialog.h
    src/app/teamsnippetsdialog.cpp
    src/app/paletteentries.h
    src/app/paletteentries.cpp
    src/knowledgebase/kbdocument.h
    src/knowledgebase/kbdocument.cpp
    src/knowledgebase/kbdocumentstore.h
    src/knowledgebase/kbdocumentstore.cpp
    src/knowledgebase/markdownexporter.h
    src/knowledgebase/markdownexporter.cpp
    src/knowledgebase/markdownhighlighter.h
    src/knowledgebase/markdownhighlighter.cpp
    src/knowledgebase/codehighlighter.h
    src/knowledgebase/codehighlighter.cpp
    src/knowledgebase/normaltextedit.h
    src/knowledgebase/normaltextedit.cpp
    src/knowledgebase/kbeditorview.h
    src/knowledgebase/kbeditorview.cpp
    src/knowledgebase/kbdiscussionpanel.h
    src/knowledgebase/kbdiscussionpanel.cpp
    src/knowledgebase/kbcategorypanel.h
    src/knowledgebase/kbcategorypanel.cpp
    src/knowledgebase/kbdoclistmodel.h
    src/knowledgebase/kbdoclistmodel.cpp
    src/knowledgebase/kbdocfilterproxymodel.h
    src/knowledgebase/kbdocfilterproxymodel.cpp
    src/knowledgebase/kbdocitemdelegate.h
    src/knowledgebase/kbdocitemdelegate.cpp
    src/knowledgebase/kbdoclistpanel.h
    src/knowledgebase/kbdoclistpanel.cpp
    src/knowledgebase/kbview.h
    src/knowledgebase/sharedkbview.cpp
    src/knowledgebase/sharedkbview.h
    src/knowledgebase/kbview.cpp
    src/knowledgebase/sharedialog.h
    src/knowledgebase/sharedialog.cpp
    src/app/tabitem.h
    src/app/tabitem.cpp
    src/app/tabbar.h
    src/app/tabbar.cpp
    src/app/tabpreviewpopup.h
    src/app/tabpreviewpopup.cpp
    src/app/framelessdialog.h
    src/app/framelessdialog.cpp
    src/app/blueprintframe.h
    src/app/blueprintframe.cpp
    src/app/accountsyncdialog.h
    src/app/accountsyncdialog.cpp
    src/app/accountsyncpanel.h
    src/app/accountsyncpanel.cpp
    src/app/settingsswitch.h
    src/app/settingsswitch.cpp
    src/app/settingswidgets.h
    src/app/settingswidgets.cpp
    src/app/settingsdialog.h
    src/app/settingsdialog.cpp
    src/app/settingssearch.cpp
    src/app/settingssearch.h
    src/app/settingsgeneralpage.h
    src/app/settingsgeneralpage.cpp
    src/app/settingsaipage.h
    src/app/settingsaipage.cpp
    src/app/settingsappearancepage.h
    src/app/settingsappearancepage.cpp
    src/app/settingsterminalpage.h
    src/app/settingsterminalpage.cpp
    src/app/settingsremotedesktoppage.h
    src/app/settingsremotedesktoppage.cpp
    src/app/settingsshortcutspage.h
    src/app/settingsshortcutspage.cpp
    src/app/settingsaccountpage.h
    src/app/settingsaccountpage.cpp
    src/app/settingssecuritypage.h
    src/app/sshkeysdialog.h
    src/app/sshkeysdialog.cpp
    src/app/settingssecuritypage.cpp
    src/app/settingsaboutpage.h
    src/app/settingsaboutpage.cpp
    src/app/badgedtoolbutton.h
    src/app/badgedtoolbutton.cpp
    src/app/upgradedialog.h
    src/app/upgradedialog.cpp
    src/team/teammodels.h
    src/team/teammodels.cpp
    src/team/teamstore.h
    src/team/teamstore.cpp
    src/team/teamlistpanel.h
    src/team/teamlistpanel.cpp
    src/team/teamdetailpanel.h
    src/team/teamdetailpanel.cpp
    src/team/createteamdialog.h
    src/team/createteamdialog.cpp
    src/team/invitemembersdialog.h
    src/team/invitemembersdialog.cpp
    src/team/teamview.h
    src/team/teamview.cpp
    src/messages/messagemodels.h
    src/messages/messagemodels.cpp
    src/messages/messagestore.h
    src/messages/messagestore.cpp
    src/messages/messagerowwidget.h
    src/messages/messagerowwidget.cpp
    src/messages/messagecenterdialog.h
    src/messages/messagecenterdialog.cpp
    src/messages/directmessagedialog.h
    src/messages/directmessagedialog.cpp
    src/app/topbar.h
    src/app/topbar.cpp
    src/app/windowcontrolbutton.h
    src/app/windowcontrolbutton.cpp
    src/app/sessionlayout.h
    src/app/sessionlayout.cpp
    src/app/focusringoverlay.h
    src/app/focusringoverlay.cpp
    src/app/sessionstatusbar.h
    src/app/sessionstatusbar.cpp
    src/app/closesessionsdialog.h
    src/app/closesessionsdialog.cpp
    src/app/conflictdialog.h
    src/app/conflictdialog.cpp
    src/app/auditlogdialog.h
    src/app/auditlogdialog.cpp
    src/app/shortcutrouter.h
    src/app/shortcutrouter.cpp
    src/app/shortcutregistry.h
    src/app/shortcutregistry.cpp
    src/app/shortcutcaptureedit.h
    src/app/shortcutcaptureedit.cpp
    src/app/shortcutcapturedialog.h
    src/app/shortcutcapturedialog.cpp
    src/app/sessionwindow.h
    src/app/sessionwindow.cpp
    src/app/sshkeyboardinteractiveprompt.h
    src/app/sshkeyboardinteractiveprompt.cpp
    src/app/autostart.h
    src/app/autostart.cpp
    src/app/shortcutdisplay.h
    src/app/shortcutdisplay.cpp
    src/app/platformmenu.h
    src/app/platformmenu.cpp
    src/app/menuicons.h
    src/app/menuicons.cpp
    src/app/opensslmodules.h
    src/app/opensslmodules.cpp
    src/app/trayicon.h
    src/app/trayicon.cpp
)

# Windows 上做成 GUI 子系统程序。不加的话 tatoterm.exe 是控制台子系统：从资源管理器
# 双击会多弹一个黑色控制台窗口，而且进程自带一个控制台——ConPTY 子进程在这种情况下
# 容易绕开伪控制台去继承父进程的标准句柄（conptyprocess.cpp 里 STARTF_USESTDHANDLES
# 那段注释记了实测经过）。其它平台上这个属性会被忽略。
set_target_properties(tatoterm PROPERTIES WIN32_EXECUTABLE ON)

# macOS：做成 .app（CMake 默认 Info.plist 就够用，图标先用系统默认；打包时
# macdeployqt 会把 Qt 框架和插件收进 bundle）。CMAKE_MACOSX_BUNDLE 在
# add_executable 之前设置，属性由它初始化。
if(APPLE)
    set_target_properties(tatoterm PROPERTIES
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_BUNDLE_NAME "TatoTerm"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.tatoterm.app"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        # 自定义 Info.plist：声明 zh_CN / zh_TW / en 三种本地化，macOS 才会
        # 把系统语言正确交给 QLocale（见 core/translator.cpp 的注释）。
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
    )
endif()

# exe 本身的图标与版本信息(资源管理器、任务栏固定、快捷方式、文件属性读的都是它)。
# 以前 exe 里没有图标资源，拷出去显示成默认的空白程序图标。运行时的窗口/托盘图标
# 是另一回事(main.cpp 的 setWindowIcon)。版本号跟 project(VERSION) 走。
if(WIN32)
    set(TATOTERM_ICO_PATH "${CMAKE_SOURCE_DIR}/assets/icons/tatoterm.ico")
    configure_file(assets/windows/tatoterm.rc.in "${CMAKE_BINARY_DIR}/tatoterm.rc" @ONLY)
    target_sources(tatoterm PRIVATE "${CMAKE_BINARY_DIR}/tatoterm.rc")
endif()

target_include_directories(tatoterm PRIVATE src)

# ---------------------------------------------------------------------------
# 三个远程桌面协议：源文件 + 链接 + 开关宏，一个协议一段
# ---------------------------------------------------------------------------
# 每段都是"源文件 + 库 + 一个 TATOTERM_WITH_xxx 宏"三件套。宏是给
# app/sessionwindow.cpp 的会话工厂用的——那里每个协议就是 switch 里的一个
# case，关掉之后对应的 case 返回 nullptr(见那个函数里的注释)。
if(TATOTERM_WITH_SPICE)
    target_sources(tatoterm PRIVATE
        src/spice/spiceclient.h
        src/spice/spiceclient.cpp
        src/spice/spiceview.h
        src/spice/spiceview.cpp
        src/spice/spicesession.h
        src/spice/spicesession.cpp
        src/spice/usbredirectdialog.h
        src/spice/usbredirectdialog.cpp
        src/spice/sharedfolderdialog.h
        src/spice/sharedfolderdialog.cpp
    )
    target_link_libraries(tatoterm PRIVATE tatoterm::spice)
    target_compile_definitions(tatoterm PRIVATE TATOTERM_WITH_SPICE)
endif()

if(TATOTERM_WITH_VNC)
    target_sources(tatoterm PRIVATE
        src/vnc/vncworker.h
        src/vnc/vncworker.cpp
        src/vnc/vncrelay.h
        src/vnc/vncrelay.cpp
        src/vnc/vncclient.h
        src/vnc/vncclient.cpp
        src/vnc/vncview.h
        src/vnc/vncview.cpp
        src/vnc/vncsession.h
        src/vnc/vncsession.cpp
    )
    target_link_libraries(tatoterm PRIVATE tatoterm::vnc)
    target_compile_definitions(tatoterm PRIVATE TATOTERM_WITH_VNC)
endif()

if(TATOTERM_WITH_RDP)
    target_sources(tatoterm PRIVATE
        src/rdp/rdpworker.h
        src/rdp/rdpworker.cpp
        src/rdp/rdpclient.h
        src/rdp/rdpclient.cpp
        src/rdp/rdpclipboard.h
        src/rdp/rdpclipboard.cpp
        src/rdp/rdpview.h
        src/rdp/rdpview.cpp
        src/rdp/rdpsession.h
        src/rdp/rdpsession.cpp
    )
    target_link_libraries(tatoterm PRIVATE tatoterm::freerdp)
    target_compile_definitions(tatoterm PRIVATE TATOTERM_WITH_RDP)
endif()

# 关于页(SettingsAboutPage)运行时依赖库版本表——CMake 配置阶段各
# find_package()/pkg_check_modules() 已经拿到这些版本号，编译期常量的方式
# 转交给 C++ 用，不用再单独 configure_file() 生成一个头文件。QT_VERSION_STR
# 是 Qt 自己在 <QtCore/qglobal.h> 里定义的现成宏，不需要在这里重复定义。
target_compile_definitions(tatoterm PRIVATE
    TATOTERM_VERSION_STR="${PROJECT_VERSION}"
    TATOTERM_RELEASE_PUBKEY="${TATOTERM_RELEASE_PUBKEY}"
    FREERDP_VERSION_STR="${TATOTERM_FREERDP_VERSION_STR}"
    SPICE_CLIENT_GLIB_VERSION_STR="${TATOTERM_SPICE_VERSION_STR}"
    VNCCLIENT_VERSION_STR="${TATOTERM_VNC_VERSION_STR}"
    QTKEYCHAIN_VERSION_STR="${TATOTERM_QTKEYCHAIN_VERSION_STR}"
    LIBSSH_VERSION_STR="${TATOTERM_LIBSSH_VERSION_STR}"
)

target_link_libraries(tatoterm
    PRIVATE
        Qt6::Widgets
        Qt6::Sql
        Qt6::Network
        Qt6::WebSockets
        tatoterm::keychain
        tatoterm::libssh
        vterm
        ptyqt
        OpenSSL::Crypto
)

# macOS 的 iconv 在单独的 libiconv 里（glibc 平台在 libc 里）。RDP 的
# CF_TEXT 兼容编码用 iconv 做 UTF-8 → GBK，macOS 链接时必须显式带上。
if(APPLE)
    target_link_libraries(tatoterm PRIVATE iconv)
endif()

# DBus 只有 Linux 要（见上面 TATOTERM_QT_COMPONENTS 那段）。配一个宏而不是让
# C++ 那边用 Q_OS_UNIX 自己猜：能不能用 DBus 是**构建期的决定**（这里链没链
# Qt6::DBus），代码里的条件编译应该跟着这个决定走，两边才不会各说各话。
if(UNIX AND NOT APPLE)
    target_link_libraries(tatoterm PRIVATE Qt6::DBus)
    target_compile_definitions(tatoterm PRIVATE TATOTERM_HAVE_DBUS)
endif()

# 见 cmake/Dependencies.cmake 里 fontconfig 那段的说明——只影响"要不要把压缩体
# 中文字体的宽度声明规范化"这一步，缺了也能正常构建运行。
if(TARGET tatoterm::fontconfig)
    target_compile_definitions(tatoterm PRIVATE TATOTERM_HAVE_FONTCONFIG)
    target_link_libraries(tatoterm PRIVATE tatoterm::fontconfig)
endif()

# 界面语言(i18n)：**源码里的字符串本身就是简体中文**，所以只维护繁体和英文两份
# .ts——zh_CN 不需要翻译文件，不装任何翻译器就是它原来的样子（见 core/translator.h
# 顶部的说明）。qt_add_translations() 干三件事：
#   1. 建 update_translations / release_translations（以及针对本目标的
#      tatoterm_lupdate / tatoterm_lrelease）目标：改完 tr() 用
#      `cmake --build build --target update_translations` 刷新 .ts；
#   2. 构建时自动把 .ts 编译成 .qm；
#   3. 把 .qm 作为资源打进可执行文件，前缀就是下面这个 RESOURCE_PREFIX，
#      运行时按 `:/i18n/tatoterm_<code>.qm` 装载（core/translator.cpp）。
# *.ts 是**要提交**的（译文在里面，人工维护）；*.qm 是构建产物，不提交。
qt_add_translations(tatoterm
    TS_FILES
        translations/tatoterm_zh_TW.ts
        translations/tatoterm_en.ts
    RESOURCE_PREFIX "/i18n"
)

# Linux 打包(install()/CPack)单独放一个文件里，不跟主 CMakeLists.txt 的目标
# 定义混在一起——见 cmake/Install.cmake 顶部注释。里面是 .desktop 文件、
# GNUInstallDirs 布局、CPack 的 DEB 生成器，整份都只对 Linux 成立，所以在
# 这里判断、而不是在那个文件内部到处加条件。Windows 的打包是另一套，见
# cmake/InstallWindows.cmake(便携目录布局、Qt/GStreamer 插件清单、依赖 DLL 闭包)。
if(UNIX AND NOT APPLE)
    include(cmake/Install.cmake)
elseif(WIN32)
    include(cmake/InstallWindows.cmake)
endif()

# spiceclient.cpp 里 GObject 的 "signals"/"emit" 之类不会跟 Qt 冲突(见文件
# 顶部注释解释的 include 顺序)，但保险起见仍然规定：任何
# #include <spice-client.h>/<glib-object.h> 的代码只能出现在 .cpp 里，不能
# 出现在被 moc 处理的头文件里(spiceclient.h 顶部注释里也重复了这条)。
