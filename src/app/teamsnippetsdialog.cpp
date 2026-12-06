#include "app/teamsnippetsdialog.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

#include "knowledgebase/kbdocumentstore.h"
#include "core/snippetstore.h"
#include "core/syncclient.h"
#include "core/teamsnippet.h"
#include "style/theme.h"
#include "team/teamstore.h"

TeamSnippetsDialog::TeamSnippetsDialog(SyncClient *syncClient, KbDocumentStore *kbStore,
                                       SnippetStore *snippetStore, TeamStore *teamStore,
                                       InsertHandler insertHandler, QWidget *parent)
    : FramelessDialog(parent), m_syncClient(syncClient), m_kbStore(kbStore),
      m_snippetStore(snippetStore), m_teamStore(teamStore), m_insertHandler(std::move(insertHandler))
{
    setWindowTitle(tr("团队片段"));
    setFixedSize(960, 620);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = new QLabel(tr("团队片段存在共享知识库文档里（tags 带 tatoterm-snippet）。"
                               "自己的共享片段直接读本地，别人的按需从服务端拉；团队共享文档一律只读。"),
                            this);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                            .arg(theme::cssRgba(theme::textAlpha(65))));
    layout->addWidget(hint);

    auto *searchRow = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("搜索团队片段…"));
    m_search->setClearButtonEnabled(true);
    searchRow->addWidget(m_search, 1);
    auto *refresh = new QPushButton(tr("刷新"), this);
    theme::styleButton(refresh, theme::ButtonVariant::Secondary);
    searchRow->addWidget(refresh);
    layout->addLayout(searchRow);
    connect(refresh, &QPushButton::clicked, this, &TeamSnippetsDialog::reload);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    m_list = new QListWidget(splitter);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    splitter->addWidget(m_list);

    auto *detail = new QWidget(splitter);
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(theme::kSpace3(), 0, 0, 0);
    detailLayout->setSpacing(theme::kSpace2());
    m_title = new QLabel(detail);
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    detailLayout->addWidget(m_title);
    m_meta = new QLabel(detail);
    m_meta->setWordWrap(true);
    m_meta->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                              .arg(theme::cssRgba(theme::textAlpha(60))));
    detailLayout->addWidget(m_meta);
    m_description = new QLabel(detail);
    m_description->setWordWrap(true);
    detailLayout->addWidget(m_description);
    m_command = new QPlainTextEdit(detail);
    m_command->setReadOnly(true);
    m_command->setFont(theme::monoFont(10));
    detailLayout->addWidget(m_command, 1);
    splitter->addWidget(detail);
    splitter->setSizes({300, 620});
    layout->addWidget(splitter, 1);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(theme::accent700().name()));
    layout->addWidget(m_status);

    auto *footer = new QHBoxLayout;
    m_insert = new QPushButton(tr("插入终端"), this);
    theme::styleButton(m_insert, theme::ButtonVariant::Secondary);
    m_insert->setEnabled(false);
    footer->addWidget(m_insert);
    m_copy = new QPushButton(tr("复制到我的片段"), this);
    theme::styleButton(m_copy, theme::ButtonVariant::Ghost);
    m_copy->setEnabled(false);
    footer->addWidget(m_copy);
    footer->addStretch(1);
    auto *close = new QPushButton(tr("关闭"), this);
    theme::styleButton(close, theme::ButtonVariant::Ghost);
    footer->addWidget(close);
    layout->addLayout(footer);

    connect(m_insert, &QPushButton::clicked, this, &TeamSnippetsDialog::insertCurrent);
    connect(m_copy, &QPushButton::clicked, this, &TeamSnippetsDialog::copyCurrent);
    connect(close, &QPushButton::clicked, this, &TeamSnippetsDialog::accept);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { showSelected(); });
    connect(m_search, &QLineEdit::returnPressed, this, &TeamSnippetsDialog::reload);

    reload();
}

void TeamSnippetsDialog::reload()
{
    m_entries.clear();
    m_list->clear();
    m_loadingId.clear();
    setCurrent(nullptr);
    addOwnEntries();
    setStatus(tr("正在拉取团队共享片段…"));
    fetchShared();
}

void TeamSnippetsDialog::addOwnEntries()
{
    QString teamName;
    for (const KbDocument &document : m_kbStore->listDocuments()) {
        if (!document.tags.contains(teamsnippet::markerTag()) || document.shareScope != KbShareScope::Team)
            continue;
        Snippet snippet;
        QString error;
        if (!teamsnippet::parseBody(m_kbStore->loadBody(document.id), document.title, document.tags, &snippet,
                                    &error))
            continue;
        const QString query = m_search != nullptr ? m_search->text().trimmed() : QString();
        if (!query.isEmpty()) {
            const QString haystack = snippet.name + QLatin1Char('\n') + snippet.description + QLatin1Char('\n')
                                     + snippet.command + QLatin1Char('\n') + snippet.tags.join(QLatin1Char(' '));
            if (!haystack.contains(query, Qt::CaseInsensitive))
                continue;
        }
        Entry entry;
        entry.id = document.id;
        entry.title = document.title;
        entry.owner = tr("我");
        for (const Team &team : (m_teamStore != nullptr ? m_teamStore->myTeams() : QVector<Team>())) {
            if (team.id == document.sharedTeamId)
                entry.team = team.name;
        }
        if (entry.team.isEmpty())
            entry.team = tr("团队");
        entry.updated = QDateTime::fromMSecsSinceEpoch(document.updatedAt).toString(QStringLiteral("MM-dd HH:mm"));
        entry.own = true;
        entry.loaded = true;
        entry.body = m_kbStore->loadBody(document.id);
        entry.snippet = snippet;
        entry.valid = true;
        m_entries.append(entry);
        auto *item = new QListWidgetItem(QStringLiteral("%1  ·  %2").arg(entry.title, entry.owner), m_list);
        item->setData(Qt::UserRole, entry.id);
    }
    if (!m_entries.isEmpty()) {
        m_list->setCurrentRow(0);
        setStatus(tr("本地有 %1 条自己共享的片段。").arg(m_entries.size()));
    }
}

void TeamSnippetsDialog::fetchShared()
{
    if (m_syncClient == nullptr || !m_syncClient->isLoggedIn()) {
        setStatus(tr("未登录账号，只显示自己共享到团队的片段。"));
        return;
    }
    QPointer<TeamSnippetsDialog> self(this);
    m_syncClient->fetchSharedDocuments(
        QStringLiteral("team"), m_search->text().trimmed(), 1,
        [self](bool ok, const QJsonObject &payload, const QString &error) {
            if (!self)
                return;
            if (!ok) {
                self->setStatus(self->tr("拉取团队片段失败：%1").arg(error), true);
                return;
            }
            self->appendShared(payload);
        });
}

void TeamSnippetsDialog::appendShared(const QJsonObject &payload)
{
    int added = 0;
    const QJsonArray documents = payload.value(QStringLiteral("documents")).toArray();
    for (const QJsonValue &value : documents) {
        const QJsonObject document = value.toObject();
        const QJsonArray tags = document.value(QStringLiteral("tags")).toArray();
        bool isSnippet = false;
        for (const QJsonValue &tag : tags) {
            if (tag.toString() == teamsnippet::markerTag()) {
                isSnippet = true;
                break;
            }
        }
        if (!isSnippet)
            continue;
        const QString id = document.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;
        bool duplicate = false;
        for (const Entry &entry : m_entries) {
            if (entry.id == id)
                duplicate = true;
        }
        if (duplicate)
            continue;
        Entry entry;
        entry.id = id;
        entry.title = document.value(QStringLiteral("title")).toString();
        entry.owner = document.value(QStringLiteral("owner")).toObject().value(QStringLiteral("name")).toString();
        entry.team = document.value(QStringLiteral("team")).toObject().value(QStringLiteral("name")).toString();
        if (entry.team.isEmpty())
            entry.team = tr("团队");
        entry.updated = document.value(QStringLiteral("updated_at")).toString().left(16).replace(QLatin1Char('T'), QLatin1Char(' '));
        m_entries.append(entry);
        auto *item = new QListWidgetItem(QStringLiteral("%1  ·  %2 / %3").arg(entry.title, entry.owner, entry.team),
                                         m_list);
        item->setData(Qt::UserRole, entry.id);
        ++added;
    }
    const int total = payload.value(QStringLiteral("total")).toInt();
    setStatus(tr("团队共享片段：本页 %1 条（共 %2 条；搜索可用关键词缩小范围）。")
                  .arg(added)
                  .arg(total));
}

TeamSnippetsDialog::Entry *TeamSnippetsDialog::entryFor(const QString &id)
{
    for (Entry &entry : m_entries) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

void TeamSnippetsDialog::showSelected()
{
    auto *item = m_list->currentItem();
    if (item == nullptr) {
        setCurrent(nullptr);
        return;
    }
    const QString id = item->data(Qt::UserRole).toString();
    Entry *entry = entryFor(id);
    if (entry == nullptr)
        return;
    if (!entry->loaded) {
        loadSharedBody(id);
        return;
    }
    setCurrent(entry);
}

void TeamSnippetsDialog::loadSharedBody(const QString &id)
{
    if (m_syncClient == nullptr)
        return;
    m_loadingId = id;
    m_title->setText(tr("加载中…"));
    m_meta->clear();
    m_description->clear();
    m_command->clear();
    m_insert->setEnabled(false);
    m_copy->setEnabled(false);
    QPointer<TeamSnippetsDialog> self(this);
    m_syncClient->fetchSharedDocument(id, [self, id](bool ok, const QJsonObject &payload, const QString &error) {
        if (!self || self->m_loadingId != id)
            return;
        Entry *entry = self->entryFor(id);
        if (entry == nullptr)
            return;
        if (!ok) {
            self->setStatus(self->tr("读取共享片段失败：%1").arg(error), true);
            return;
        }
        entry->body = payload.value(QStringLiteral("body")).toString();
        entry->title = payload.value(QStringLiteral("title")).toString(entry->title);
        entry->owner = payload.value(QStringLiteral("owner")).toObject().value(QStringLiteral("name")).toString(entry->owner);
        entry->team = payload.value(QStringLiteral("team")).toObject().value(QStringLiteral("name")).toString(entry->team);
        if (entry->team.isEmpty())
            entry->team = tr("团队");
        QString parseError;
        entry->valid = teamsnippet::parseBody(
            entry->body, entry->title,
            [&]() {
                QStringList tags;
                for (const QJsonValue &tag : payload.value(QStringLiteral("tags")).toArray())
                    tags.append(tag.toString());
                return tags;
            }(),
            &entry->snippet, &parseError);
        entry->loaded = true;
        if (!entry->valid) {
            self->setStatus(self->tr("片段格式不合法：%1").arg(parseError), true);
            return;
        }
        self->setCurrent(entry);
    });
}

void TeamSnippetsDialog::setCurrent(Entry *entry)
{
    if (entry == nullptr || !entry->valid) {
        m_title->setText(tr("选择一条团队片段"));
        m_meta->clear();
        m_description->clear();
        m_command->clear();
        m_insert->setEnabled(false);
        m_copy->setEnabled(false);
        return;
    }
    m_title->setText(entry->snippet.name);
    QString meta = tr("%1 · %2").arg(entry->owner, entry->team);
    if (!entry->updated.isEmpty())
        meta += QStringLiteral(" · ") + entry->updated;
    if (!entry->snippet.tags.isEmpty())
        meta += QStringLiteral(" · #") + entry->snippet.tags.join(QStringLiteral(" #"));
    m_meta->setText(meta);
    m_description->setText(entry->snippet.description);
    m_command->setPlainText(entry->snippet.command);
    m_insert->setEnabled(true);
    m_copy->setEnabled(true);
}

void TeamSnippetsDialog::insertCurrent()
{
    auto *item = m_list->currentItem();
    Entry *entry = item != nullptr ? entryFor(item->data(Qt::UserRole).toString()) : nullptr;
    if (entry == nullptr || !entry->valid)
        return;
    if (!m_insertHandler || !m_insertHandler(entry->snippet.command)) {
        setStatus(tr("当前没有可插入的终端，先切到一个终端标签。"), true);
        return;
    }
    setStatus(tr("已插入到终端输入行。"));
}

void TeamSnippetsDialog::copyCurrent()
{
    auto *item = m_list->currentItem();
    Entry *entry = item != nullptr ? entryFor(item->data(Qt::UserRole).toString()) : nullptr;
    if (entry == nullptr || !entry->valid)
        return;
    Snippet snippet = entry->snippet;
    snippet.id.clear();
    if (m_snippetStore == nullptr || m_snippetStore->add(snippet).isEmpty()) {
        setStatus(tr("复制到我的片段失败。"), true);
        return;
    }
    setStatus(tr("已复制到「我的片段」，可在命令片段窗口里修改。"));
}

void TeamSnippetsDialog::setStatus(const QString &text, bool error)
{
    m_status->setText(text);
    m_status->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                .arg(error ? QStringLiteral("#c0392b") : theme::accent700().name()));
}
