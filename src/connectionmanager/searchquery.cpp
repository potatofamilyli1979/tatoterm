#include "connectionmanager/searchquery.h"

SearchQuery parseSearchQuery(const QString &text)
{
    SearchQuery query;
    const QStringList tokens = text.split(QChar(' '), Qt::SkipEmptyParts);
    for (const QString &token : tokens) {
        if (token.startsWith(QStringLiteral("group:"), Qt::CaseInsensitive)) {
            query.groupNameFilter = token.mid(6);
        } else if (token.startsWith(QStringLiteral("proto:"), Qt::CaseInsensitive)) {
            query.protocolFilter = token.mid(6).toLower();
        } else {
            query.freeTerms << token;
        }
    }
    return query;
}

bool searchQueryMatches(const SearchQuery &query, const ConnectionProfile &profile, const QString &groupName)
{
    if (!query.groupNameFilter.isEmpty() && !groupName.contains(query.groupNameFilter, Qt::CaseInsensitive))
        return false;

    if (!query.protocolFilter.isEmpty() &&
        connectionProtocolCode(profile.protocol) != query.protocolFilter)
        return false;

    for (const QString &term : query.freeTerms) {
        bool hit = profile.name.contains(term, Qt::CaseInsensitive) ||
                   profile.host.contains(term, Qt::CaseInsensitive);
        if (!hit) {
            for (const QString &tag : profile.tags) {
                if (tag.contains(term, Qt::CaseInsensitive)) {
                    hit = true;
                    break;
                }
            }
        }
        if (!hit)
            return false;
    }
    return true;
}
