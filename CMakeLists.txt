cmake_minimum_required(VERSION 3.16)
project(tatoterm LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Network DBus)
find_package(Qt6Keychain REQUIRED)

find_package(PkgConfig REQUIRED)
pkg_check_modules(QTERMWIDGET REQUIRED IMPORTED_TARGET qtermwidget6)
pkg_check_modules(SPICE_CLIENT_GLIB REQUIRED IMPORTED_TARGET spice-client-glib-2.0)
pkg_check_modules(VNCCLIENT REQUIRED IMPORTED_TARGET libvncclient)
pkg_check_modules(FREERDP REQUIRED IMPORTED_TARGET freerdp3)
pkg_check_modules(FREERDP_CLIENT REQUIRED IMPORTED_TARGET freerdp-client3)
pkg_check_modules(WINPR REQUIRED IMPORTED_TARGET winpr3)

add_executable(tatoterm
    assets/icons.qrc
    assets/qss.qrc
    src/main.cpp
    src/style/theme.h
    src/style/theme.cpp
    src/style/colorschemewatcher.h
    src/style/colorschemewatcher.cpp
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
    src/core/syncclient.h
    src/core/syncclient.cpp
    src/core/truststore.h
    src/core/truststore.cpp
    src/terminal/terminalsessionbase.h
    src/terminal/terminalsessionbase.cpp
    src/terminal/localterminalsession.h
    src/terminal/localterminalsession.cpp
    src/terminal/sshsession.h
    src/terminal/sshsession.cpp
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
    src/knowledgebase/kbview.cpp
    src/app/tabitem.h
    src/app/tabitem.cpp
    src/app/tabbar.h
    src/app/tabbar.cpp
    src/app/tabpreviewpopup.h
    src/app/tabpreviewpopup.cpp
    src/app/framelessdialog.h
    src/app/framelessdialog.cpp
    src/app/accountsyncdialog.h
    src/app/accountsyncdialog.cpp
    src/app/topbar.h
    src/app/topbar.cpp
    src/app/sessionstatusbar.h
    src/app/sessionstatusbar.cpp
    src/app/closesessionsdialog.h
    src/app/closesessionsdialog.cpp
    src/app/shortcutrouter.h
    src/app/shortcutrouter.cpp
    src/app/sessionwindow.h
    src/app/sessionwindow.cpp
    src/app/trayicon.h
    src/app/trayicon.cpp
)

target_include_directories(tatoterm PRIVATE src)

target_link_libraries(tatoterm
    PRIVATE
        Qt6::Widgets
        Qt6::Sql
        Qt6::Network
        Qt6::DBus
        PkgConfig::QTERMWIDGET
        Qt6Keychain::Qt6Keychain
        PkgConfig::SPICE_CLIENT_GLIB
        PkgConfig::VNCCLIENT
        PkgConfig::FREERDP
        PkgConfig::FREERDP_CLIENT
        PkgConfig::WINPR
)

# spiceclient.cpp 里 GObject 的 "signals"/"emit" 之类不会跟 Qt 冲突(见文件
# 顶部注释解释的 include 顺序)，但保险起见仍然规定：任何
# #include <spice-client.h>/<glib-object.h> 的代码只能出现在 .cpp 里，不能
# 出现在被 moc 处理的头文件里(spiceclient.h 顶部注释里也重复了这条)。
