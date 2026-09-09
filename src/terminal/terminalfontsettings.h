#pragma once

#include <QFont>

// 终端字体解析——从 QSettings 的 terminal/ 域读(设置页 SettingsTerminalPage
// 写进去的)，TerminalSessionBase(QTermWidget)和 TermWidget(实验性引擎，见
// terminal/experimental/termwidget.h)共用同一份逻辑，不重复实现一遍，见
// terminalsessionbase.cpp 里原来的实现和这次抽出来的说明。
QFont resolveTerminalMonoFont(int pointSize);
QFont settingsTerminalFont();
