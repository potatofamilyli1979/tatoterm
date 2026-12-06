#pragma once

#include <QHash>
#include <QString>
#include <QVector>

#include "core/connectionprofile.h"
#include "core/snippet.h"
#include "knowledgebase/kbdocument.h"

// 全局命令面板里一条可执行的结果。**纯数据 + 纯排序逻辑**，不碰界面：
// 连接、知识库文档、动作三路来源在这里合并、过滤、打分、截断，面板只负责
// 画出来和把选中的那条交回调用方。
//
// 为什么要单独抽出来：面板的"搜什么、谁排前面"很容易变成界面代码里一坨
// 难测的 if；抽成函数之后可以直接用临时 ProfileStore/KbDocumentStore 的数
// 据做单测（tools/unit-tests/command_palette.cpp）。
enum class PaletteEntryKind { Action, Snippet, Connection, KnowledgeDocument };

struct PaletteAction
{
    QString id;    // 调用方定义，选中后原样回传
    QString title; // "新建本地终端"
    QString hint;  // 右侧/下方的说明，可空
};

struct PaletteEntry
{
    PaletteEntryKind kind = PaletteEntryKind::Action;
    QString id; // Connection: profile id（十进制字符串）；KnowledgeDocument: 文档 id；Action: action id
    QString title;
    QString subtitle;
    int score = 0;
};

// query 为空时给一份"启动器"默认列表：动作 + 连接 + 最近改过的几篇文档。
// 非空时走跟连接列表一致的 token 语义（group:/proto: + 自由词），文档和
// 动作按自由词做"每个词都要命中"的匹配。
QVector<PaletteEntry> buildPaletteEntries(const QString &query, const QVector<ConnectionProfile> &profiles,
                                          const QHash<qint64, QString> &groupNames,
                                          const QVector<KbDocument> &documents,
                                          const QVector<Snippet> &snippets,
                                          const QVector<PaletteAction> &actions);
