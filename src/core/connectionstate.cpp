#include "core/connectionstate.h"

#include <QCoreApplication>

QString connectionStateLabel(ConnectionState state)
{
    switch (state) {
    case ConnectionState::Connecting:
        return QCoreApplication::translate("ConnectionState", "连接中");
    case ConnectionState::Connected:
        return QCoreApplication::translate("ConnectionState", "已连接");
    case ConnectionState::Reconnecting:
        return QCoreApplication::translate("ConnectionState", "重连中");
    case ConnectionState::Failed:
        return QCoreApplication::translate("ConnectionState", "失败");
    case ConnectionState::Closed:
        return QCoreApplication::translate("ConnectionState", "已关闭");
    }
    return QString();
}
