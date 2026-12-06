#pragma once

#include <QHash>
#include <QString>

#include "core/snippet.h"

class QWidget;

// 插入片段前填 `{{变量}}` 的小窗口。没有变量的片段不会走到这里（调用方直接
// 插入）。返回值 false = 用户取消。
bool promptSnippetValues(const Snippet &snippet, QWidget *parent, QHash<QString, QString> *values);
