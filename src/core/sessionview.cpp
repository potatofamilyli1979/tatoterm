#include "core/sessionview.h"

QString SessionView::protocolCode(Protocol protocol)
{
    switch (protocol) {
    case Protocol::Local:
        return QStringLiteral("LOCAL");
    case Protocol::Ssh:
        return QStringLiteral("SSH");
    case Protocol::Rdp:
        return QStringLiteral("RDP");
    case Protocol::Spice:
        return QStringLiteral("SPICE");
    case Protocol::Vnc:
        return QStringLiteral("VNC");
    case Protocol::Assist:
        return QStringLiteral("ASSIST");
    }
    return QString();
}
