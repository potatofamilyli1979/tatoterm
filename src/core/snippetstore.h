#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include "core/snippet.h"

// 命令片段的本地存储：一个 JSON 文件（默认 AppDataLocation/snippets.json），
// QSaveFile 原子写。跟知识库的 .md/sidecar 分开——片段是"可执行的模板"，
// 不是文档正文；跟 ProfileStore 的 SQLite 也分开，这里没有账号同步的需求
// （要共享给团队走"导出到知识库"，由知识库自己的共享范围决定）。
//
// 坏数据当空：文件不存在/JSON 坏了都只让列表为空，不能因此挡住终端。
class SnippetStore : public QObject
{
    Q_OBJECT

public:
    explicit SnippetStore(const QString &filePath = QString(), QObject *parent = nullptr);

    static QString defaultFilePath();

    QVector<Snippet> snippets() const { return m_snippets; }
    // 按 id 找；没有返回空 Snippet（id 为空）。
    Snippet snippet(const QString &id) const;

    // 新增：空 id 由 store 分配；返回最终 id，失败返回空。
    QString add(Snippet snippet);
    bool update(const Snippet &snippet);
    bool remove(const QString &id);

    QString lastError() const { return m_lastError; }

signals:
    void changed();

private:
    bool load();
    bool save();
    int indexOf(const QString &id) const;

    QString m_filePath;
    QVector<Snippet> m_snippets;
    QString m_lastError;
};
