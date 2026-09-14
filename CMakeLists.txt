cmake_minimum_required(VERSION 3.16)
# 0.1.0：这是这个项目第一次给自己定版本号(Phase 6d 之前 project() 没写
# VERSION，about 页也没有真实版本号可显示)，仓库里也没有任何 tag/changelog
# 能推出"应该是几"，先给一个合理的起点，后面每次发布再按语义化版本递增。
# C：给 vterm 静态库用(libvterm 是纯 C 源码)——不声明这个语言，CMake 不会
# 报错，只会静默把 .c 源文件从目标里丢掉，链接 tatoterm 时才会冒出一堆
# vterm_* 符号未定义的错误，排查过一次，见 git log 里这一行的提交说明。
project(tatoterm VERSION 0.6.7 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# WebSockets：团队远程协助的实时通道（docs/REMOTE_ASSIST.md）。Debian 上是
# qt6-websockets-dev，跟其它 Qt 模块一样是必需依赖——不加这个的话协助那一块
# 整个编不了，与其搞成可选特性，不如现在就要求上。
find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Network DBus WebSockets LinguistTools)
find_package(Qt6Keychain REQUIRED)
# libssh——SSH 会话和 SFTP 面板共用一条连接，见 src/ssh/sshworker.h 顶部说明。
# 需要 0.11+：SSH_OPTIONS_PROXYJUMP(原生跳板机)是那一版加的。
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBSSH REQUIRED IMPORTED_TARGET libssh>=0.11)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SPICE_CLIENT_GLIB REQUIRED IMPORTED_TARGET spice-client-glib-2.0)
pkg_check_modules(VNCCLIENT REQUIRED IMPORTED_TARGET libvncclient)
pkg_check_modules(FREERDP REQUIRED IMPORTED_TARGET freerdp3)
pkg_check_modules(FREERDP_CLIENT REQUIRED IMPORTED_TARGET freerdp-client3)
# 升级包的 Ed25519 验签（update/updateinstaller.cpp）。libssh 本来就链着
# libcrypto，这不是新引入的依赖，只是现在我们自己也直接用它。
find_package(OpenSSL REQUIRED)
# 升级包签名公钥（base64，32 字节 raw），由 packaging/release/sign-release.py
# genkey 生成。**只是公钥**，不是秘密，可以写进构建脚本。留空 = 这份构建不做
# 程序内自动安装，升级窗口退回"用浏览器下载"——宁可麻烦一点，也不装一个没法
# 验证来源的可执行文件。发布构建：cmake -DTATOTERM_RELEASE_PUBKEY=<公钥> ...
set(TATOTERM_RELEASE_PUBKEY "" CACHE STRING "升级包 Ed25519 签名公钥（base64）")
pkg_check_modules(WINPR REQUIRED IMPORTED_TARGET winpr3)

# 中文字体宽度规范化(src/style/cjkfontnormalizer.cpp)要用 fontconfig 定位用户
# 选中的那款字体文件在磁盘上的位置。Qt 在 Linux 上本来就依赖 fontconfig，但
# **开发包**(libfontconfig-dev)不一定装了，所以这里是可选依赖：找不到就加不了
# TATOTERM_HAVE_FONTCONFIG，那份逻辑自动跳过，行为退回"Qt 会把压缩体中文字体
# 横向拉伸"的老样子，不让整个项目编不过。
pkg_check_modules(FONTCONFIG IMPORTED_TARGET fontconfig)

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
# 说明。这一版只编了 Unix 后端。
add_library(ptyqt STATIC
    src/terminal/experimental/ptyqt/ptyqt.cpp
    src/terminal/experimental/ptyqt/ptyqt.h
    src/terminal/experimental/ptyqt/iptyprocess.h
    src/terminal/experimental/ptyqt/unixptyprocess.cpp
    src/terminal/experimental/ptyqt/unixptyprocess.h
)
target_include_directories(ptyqt PUBLIC src/terminal/experimental/ptyqt)
target_link_libraries(ptyqt PUBLIC Qt6::Core)

add_executable(tatoterm
    assets/fonts.qrc
    assets/icons.qrc
    assets/qss.qrc
    src/main.cpp
    src/style/theme.h
    src/style/theme.cpp
    src/style/cjkfontnormalizer.h
    src/style/cjkfontnormalizer.cpp
    src/style/colorschemewatcher.h
    src/style/colorschemewatcher.cpp
    src/core/logging.h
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
    src/core/proxydialer.h
    src/core/proxydialer.cpp
    src/core/syncclient.h
    src/core/syncclient.cpp
    src/core/truststore.h
    src/core/truststore.cpp
    src/core/translator.h
    src/core/translator.cpp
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
    src/ssh/shellintegration.h
    src/ssh/sshworker.cpp
    src/ssh/sshworker.h
    src/terminal/sshsession.cpp
    src/terminal/experimental/termwidget.h
    src/terminal/experimental/termwidget.cpp
    src/remotedisplay/clipboardpolicy.h
    src/remotedisplay/remotedisplayview.h
    src/remotedisplay/remotedisplayview.cpp
    src/remotedisplay/floatingtoolbar.h
    src/remotedisplay/floatingtoolbar.cpp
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
    src/rdp/rdpworker.h
    src/rdp/rdpworker.cpp
    src/rdp/rdpclient.h
    src/rdp/rdpclient.cpp
    src/rdp/rdpdesktopsize.h
    src/rdp/rdpdesktopsize.cpp
    src/rdp/rdpview.h
    src/rdp/rdpview.cpp
    src/rdp/rdpsession.h
    src/rdp/rdpsession.cpp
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
    src/connectionmanager/quickconnectdialog.h
    src/connectionmanager/quickconnectdialog.cpp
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
    src/app/topbar.h
    src/app/topbar.cpp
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
    src/app/autostart.h
    src/app/autostart.cpp
    src/app/trayicon.h
    src/app/trayicon.cpp
)

target_include_directories(tatoterm PRIVATE src)

# 关于页(SettingsAboutPage)运行时依赖库版本表——CMake 配置阶段各
# find_package()/pkg_check_modules() 已经拿到这些版本号，编译期常量的方式
# 转交给 C++ 用，不用再单独 configure_file() 生成一个头文件。QT_VERSION_STR
# 是 Qt 自己在 <QtCore/qglobal.h> 里定义的现成宏，不需要在这里重复定义。
target_compile_definitions(tatoterm PRIVATE
    TATOTERM_VERSION_STR="${PROJECT_VERSION}"
    TATOTERM_RELEASE_PUBKEY="${TATOTERM_RELEASE_PUBKEY}"
    FREERDP_VERSION_STR="${FREERDP_VERSION}"
    SPICE_CLIENT_GLIB_VERSION_STR="${SPICE_CLIENT_GLIB_VERSION}"
    VNCCLIENT_VERSION_STR="${VNCCLIENT_VERSION}"
    QTKEYCHAIN_VERSION_STR="${Qt6Keychain_VERSION}"
    LIBSSH_VERSION_STR="${LIBSSH_VERSION}"
)

target_link_libraries(tatoterm
    PRIVATE
        Qt6::Widgets
        Qt6::Sql
        Qt6::Network
        Qt6::WebSockets
        Qt6::DBus
        Qt6Keychain::Qt6Keychain
        PkgConfig::LIBSSH
        PkgConfig::SPICE_CLIENT_GLIB
        PkgConfig::VNCCLIENT
        PkgConfig::FREERDP
        PkgConfig::FREERDP_CLIENT
        PkgConfig::WINPR
        vterm
        ptyqt
        OpenSSL::Crypto
)

# 见上面 pkg_check_modules(FONTCONFIG) 那段的说明——只影响"要不要把压缩体中文字体
# 的宽度声明规范化"这一步，缺了也能正常构建运行。
if(FONTCONFIG_FOUND)
    target_compile_definitions(tatoterm PRIVATE TATOTERM_HAVE_FONTCONFIG)
    target_link_libraries(tatoterm PRIVATE PkgConfig::FONTCONFIG)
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
# 定义混在一起——见 cmake/Install.cmake 顶部注释。
include(cmake/Install.cmake)

# spiceclient.cpp 里 GObject 的 "signals"/"emit" 之类不会跟 Qt 冲突(见文件
# 顶部注释解释的 include 顺序)，但保险起见仍然规定：任何
# #include <spice-client.h>/<glib-object.h> 的代码只能出现在 .cpp 里，不能
# 出现在被 moc 处理的头文件里(spiceclient.h 顶部注释里也重复了这条)。
