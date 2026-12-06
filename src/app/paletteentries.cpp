#include "app/paletteentries.h"

#include <algorithm>

#include "connectionmanager/searchquery.h"

namespace
{
constexpr int kMaxEntries = 80;
constexpr int kRecentDocumentLimit = 8;

bool containsAll(const QStringList &terms, const QString &haystackFolded)
{
    for (const QString &term : terms) {
        if (!haystackFolded.contains(term))
            return false;
    }
    return true;
}

int kindPriority(PaletteEntryKind kind)
{
    switch (kind) {
    case PaletteEntryKind::Action:
        return 0;
    case PaletteEntryKind::Snippet:
        return 1;
    case PaletteEntryKind::Connection:
        return 2;
    case PaletteEntryKind::KnowledgeDocument:
        return 3;
    }
    return 3;
}

QString connectionEndpoint(const ConnectionProfile &profile)
{
    QString endpoint = profile.username.isEmpty()
                           ? profile.host
                           : QStringLiteral("%1@%2").arg(profile.username, profile.host);
    if (profile.port != 0)
        endpoint += QStringLiteral(":%1").arg(profile.port);
    return endpoint;
}
} // namespace

QVector<PaletteEntry> buildPaletteEntries(const QString &query, const QVector<ConnectionProfile> &profiles,
                                          const QHash<qint64, QString> &groupNames,
                                          const QVector<KbDocument> &documents,
                                          const QVector<Snippet> &snippets,
                                          const QVector<PaletteAction> &actions)
{
    const SearchQuery parsed = parseSearchQuery(query);
    const bool emptyQuery = query.trimmed().isEmpty();
    QStringList terms;
    for (const QString &term : parsed.freeTerms)
        terms.append(term.toCaseFolded());

    QVector<PaletteEntry> entries;

    // ── 动作 ──
    // 空查询时排最前面：命令面板首先是个启动器。有关键词时按标题/说明匹配。
    for (int actionIndex = 0; actionIndex < actions.size(); ++actionIndex) {
        const PaletteAction &action = actions.at(actionIndex);
        PaletteEntry entry;
        entry.kind = PaletteEntryKind::Action;
        entry.id = action.id;
        entry.title = action.title;
        entry.subtitle = action.hint;
        const QString foldedTitle = action.title.toCaseFolded();
        if (emptyQuery) {
            // 空查询时按调用方给的顺序展示（启动器顺序是有意义的），不减到
            // 跟其他类别同分。
            entry.score = 100 - actionIndex;
            entries.append(entry);
            continue;
        }
        if (terms.isEmpty())
            continue; // 只给了 group:/proto: 这类结构化过滤，动作不参与
        const QString haystack = action.title + QLatin1Char('\n') + action.hint;
        if (!containsAll(terms, haystack.toCaseFolded()))
            continue;
        if (foldedTitle.startsWith(terms.first()))
            entry.score = 90;
        else if (foldedTitle.contains(terms.first()))
            entry.score = 80;
        else
            entry.score = 60;
        entries.append(entry);
    }

    // ── 命令片段 ──
    // 空查询给最近改过的几段（片段比连接更"手上常用"）；有关键词时标题、
    // 说明、标签、命令正文都参与匹配——"df" 这种词大概率只在命令里。
    QVector<Snippet> snippetList = snippets;
    std::sort(snippetList.begin(), snippetList.end(), [](const Snippet &a, const Snippet &b) {
        return a.updatedAt > b.updatedAt;
    });
    constexpr int kRecentSnippetLimit = 8;
    int snippetsAdded = 0;
    for (const Snippet &snippet : snippetList) {
        if (emptyQuery && snippetsAdded >= kRecentSnippetLimit)
            break;
        const QString haystack = snippet.name + QLatin1Char('\n') + snippet.description + QLatin1Char('\n')
                                 + snippet.tags.join(QLatin1Char(' ')) + QLatin1Char('\n') + snippet.command;
        if (!emptyQuery) {
            if (terms.isEmpty() || !containsAll(terms, haystack.toCaseFolded()))
                continue;
        }
        PaletteEntry entry;
        entry.kind = PaletteEntryKind::Snippet;
        entry.id = snippet.id;
        entry.title = snippet.name;
        // 行首已经有「片段」类别标签，这里只放标签。
        entry.subtitle = snippet.tags.isEmpty()
                             ? QString()
                             : QStringLiteral("#%1").arg(snippet.tags.join(QStringLiteral(" #")));
        if (emptyQuery) {
            entry.score = 90 - snippetsAdded;
        } else {
            const QString foldedTitle = snippet.name.toCaseFolded();
            const QString first = terms.value(0);
            if (foldedTitle.startsWith(first))
                entry.score = 88;
            else if (foldedTitle.contains(first))
                entry.score = 78;
            else
                entry.score = 50;
        }
        entries.append(entry);
        ++snippetsAdded;
    }

    // ── 连接 ──
    // 连接沿用跟主机列表完全一样的 SearchQuery；排序上再按命中的字段给分，
    // 保证"名字开头就是你打的字"排在"标签里恰好有这个字"前面。
    for (const ConnectionProfile &profile : profiles) {
        const QString groupName = groupNames.value(profile.groupId);
        if (!emptyQuery && !searchQueryMatches(parsed, profile, groupName))
            continue;
        PaletteEntry entry;
        entry.kind = PaletteEntryKind::Connection;
        entry.id = QString::number(profile.id);
        entry.title = profile.name;
        entry.subtitle = connectionProtocolCode(profile.protocol).toUpper();
        const QString endpoint = connectionEndpoint(profile);
        if (!endpoint.isEmpty())
            entry.subtitle += QStringLiteral(" · ") + endpoint;
        if (!groupName.isEmpty())
            entry.subtitle += QStringLiteral(" · ") + groupName;
        if (emptyQuery) {
            entry.score = 80;
        } else {
            const QString foldedName = profile.name.toCaseFolded();
            const QString first = terms.value(0);
            if (foldedName.startsWith(first))
                entry.score = 85;
            else if (foldedName.contains(first))
                entry.score = 75;
            else if (profile.host.toCaseFolded().contains(first))
                entry.score = 70;
            else
                entry.score = 40; // 只命中了标签/分组
        }
        entries.append(entry);
    }

    // ── 知识库文档 ──
    // 空查询只给最近改过的几篇；有关键词时按标题/分类/标签/摘要匹配（不读
    // 正文——命令面板每敲一个字都扫一遍所有 .md 太贵，标题/摘要已经够用）。
    QVector<KbDocument> docs = documents;
    std::sort(docs.begin(), docs.end(), [](const KbDocument &a, const KbDocument &b) {
        return a.updatedAt > b.updatedAt;
    });
    int docsAdded = 0;
    for (const KbDocument &doc : docs) {
        if (emptyQuery && docsAdded >= kRecentDocumentLimit)
            break;
        const QString haystack = doc.title + QLatin1Char('\n') + doc.categoryPath + QLatin1Char('\n')
                                 + doc.tags.join(QLatin1Char(' ')) + QLatin1Char('\n') + doc.summary;
        const QString foldedHaystack = haystack.toCaseFolded();
        if (!emptyQuery) {
            if (terms.isEmpty() || !containsAll(terms, foldedHaystack))
                continue;
        }
        PaletteEntry entry;
        entry.kind = PaletteEntryKind::KnowledgeDocument;
        entry.id = doc.id;
        entry.title = doc.title;
        // 行首已经有「知识库」这个类别标签，这里只放分类和标签，不重复。
        entry.subtitle = doc.categoryPath;
        if (!doc.tags.isEmpty()) {
            if (!entry.subtitle.isEmpty())
                entry.subtitle += QStringLiteral(" · ");
            entry.subtitle += QStringLiteral("#") + doc.tags.join(QStringLiteral(" #"));
        }
        if (emptyQuery) {
            // 空查询只放最近几篇，分数按"越新越高"递减，保证排序后仍是
            // 更新时间倒序（同分时会掉进按标题排序）。
            entry.score = 30 - docsAdded;
        } else {
            const QString foldedTitle = doc.title.toCaseFolded();
            const QString first = terms.value(0);
            if (foldedTitle.startsWith(first))
                entry.score = 65;
            else if (foldedTitle.contains(first))
                entry.score = 55;
            else
                entry.score = 35;
        }
        entries.append(entry);
        ++docsAdded;
    }

    std::stable_sort(entries.begin(), entries.end(), [](const PaletteEntry &a, const PaletteEntry &b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (kindPriority(a.kind) != kindPriority(b.kind))
            return kindPriority(a.kind) < kindPriority(b.kind);
        return a.title.localeAwareCompare(b.title) < 0;
    });
    if (entries.size() > kMaxEntries)
        entries.resize(kMaxEntries);
    return entries;
}
