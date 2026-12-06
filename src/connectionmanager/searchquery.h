#pragma once

#include <QString>
#include <QStringList>

#include "core/connectionprofile.h"

// 解析形如 `group:k8s-node proto:ssh web-0` 的搜索输入——`group:`/`proto:`
// 是结构化过滤器，其余空格分隔的词按子串匹配到名称/地址/标签(词之间是
// "与"，同一个词命中任意字段就算数)。HostListView 和 CommandPaletteDialog
// 共用这一份解析/匹配逻辑，不各自实现一遍子串匹配。
struct SearchQuery
{
    QString groupNameFilter; // 空 = 不过滤
    QString protocolFilter;  // 空 = 不过滤；小写协议码，如 "ssh"
    QStringList freeTerms;
};

SearchQuery parseSearchQuery(const QString &text);

// groupName 是这条 profile 所在分组的名字——调用方从 groupId 解析出来传
// 进来(这个函数不碰 ProfileStore)，因为用户输入的 group: 过滤器是名字，
// 不是内部 id。
bool searchQueryMatches(const SearchQuery &query, const ConnectionProfile &profile, const QString &groupName);
