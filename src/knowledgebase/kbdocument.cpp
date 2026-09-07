#include "knowledgebase/kbdocument.h"

QString kbShareScopeCode(KbShareScope scope)
{
    switch (scope) {
    case KbShareScope::Team:
        return QStringLiteral("team");
    case KbShareScope::Public:
        return QStringLiteral("public");
    case KbShareScope::Private:
    default:
        return QStringLiteral("private");
    }
}

KbShareScope kbShareScopeFromCode(const QString &code)
{
    if (code == QStringLiteral("team"))
        return KbShareScope::Team;
    if (code == QStringLiteral("public"))
        return KbShareScope::Public;
    return KbShareScope::Private;
}
