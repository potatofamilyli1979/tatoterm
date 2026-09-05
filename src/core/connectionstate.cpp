#include "core/connectionstate.h"

QString connectionStateLabel(ConnectionState state)
{
    switch (state) {
    case ConnectionState::Connecting:
        return QStringLiteral("连接中");
    case ConnectionState::Connected:
        return QStringLiteral("已连接");
    case ConnectionState::Reconnecting:
        return QStringLiteral("重连中");
    case ConnectionState::Failed:
        return QStringLiteral("失败");
    case ConnectionState::Closed:
        return QStringLiteral("已关闭");
    }
    return QString();
}
