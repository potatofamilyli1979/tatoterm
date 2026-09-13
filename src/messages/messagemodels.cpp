#include "messages/messagemodels.h"

QString messageCategoryCode(MessageCategory category)
{
    switch (category) {
    case MessageCategory::Invite:
        return QStringLiteral("invite");
    case MessageCategory::Apply:
        return QStringLiteral("apply");
    case MessageCategory::Share:
        return QStringLiteral("share");
    case MessageCategory::Assist:
        return QStringLiteral("assist");
    case MessageCategory::System:
    default:
        return QStringLiteral("system");
    }
}

MessageCategory messageCategoryFromCode(const QString &code)
{
    if (code == QStringLiteral("invite"))
        return MessageCategory::Invite;
    if (code == QStringLiteral("apply"))
        return MessageCategory::Apply;
    if (code == QStringLiteral("share"))
        return MessageCategory::Share;
    if (code == QStringLiteral("assist"))
        return MessageCategory::Assist;
    return MessageCategory::System;
}
