#include "app/snippetdialog.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>

#include "app/snippetprompt.h"
#include "core/snippetstore.h"
#include "style/theme.h"

namespace
{
QString snippetLabel(const Snippet &snippet)
{
    if (snippet.tags.isEmpty())
        return snippet.name;
    return QStringLiteral("%1   #%2").arg(snippet.name, snippet.tags.join(QStringLiteral(" #")));
}
} // namespace

SnippetDialog::SnippetDialog(SnippetStore *store, QWidget *parent) : FramelessDialog(parent), m_store(store)
{
    setWindowTitle(tr("命令片段"));
    setFixedSize(780, 600);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = new QLabel(tr("命令里可以用 {{变量}} 或 {{变量:默认值}}；插入只写进终端输入行，不自动执行。"
                               "片段存在本地，可用「共享到团队…」发布到团队，或「存到知识库」作为文档保存。"),
                            this);
    hint->setWordWrap(true);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    layout->addWidget(hint);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    auto *left = new QWidget(splitter);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(theme::kSpace2());
    m_search = new QLineEdit(left);
    m_search->setPlaceholderText(tr("过滤片段…"));
    m_search->setClearButtonEnabled(true);
    leftLayout->addWidget(m_search);
    m_list = new QListWidget(left);
    leftLayout->addWidget(m_list, 1);
    auto *newButton = new QPushButton(tr("新建"), left);
    theme::styleButton(newButton, theme::ButtonVariant::Ghost);
    leftLayout->addWidget(newButton);
    splitter->addWidget(left);

    auto *right = new QWidget(splitter);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(theme::kSpace2());
    auto *nameRow = new QHBoxLayout;
    m_name = new QLineEdit(right);
    m_name->setPlaceholderText(tr("片段名称（必填）"));
    m_tags = new QLineEdit(right);
    m_tags->setPlaceholderText(tr("标签，空格分隔"));
    nameRow->addWidget(m_name, 2);
    nameRow->addWidget(m_tags, 1);
    rightLayout->addLayout(nameRow);
    m_description = new QLineEdit(right);
    m_description->setPlaceholderText(tr("一句话说明（可选）"));
    rightLayout->addWidget(m_description);
    m_command = new QPlainTextEdit(right);
    m_command->setFont(theme::monoFont(10));
    m_command->setPlaceholderText(QStringLiteral("df -h /var/log\n# 或者\ntail -f {{path:/var/log/syslog}}"));
    rightLayout->addWidget(m_command, 1);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({220, 500});
    layout->addWidget(splitter, 1);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(theme::accent700().name()));
    layout->addWidget(m_status);

    auto *teamRow = new QHBoxLayout;
    auto *teamView = new QPushButton(tr("团队片段…"), this);
    theme::styleButton(teamView, theme::ButtonVariant::Ghost);
    teamRow->addWidget(teamView);
    m_shareTeam = new QPushButton(tr("共享到团队…"), this);
    theme::styleButton(m_shareTeam, theme::ButtonVariant::Ghost);
    teamRow->addWidget(m_shareTeam);
    teamRow->addStretch(1);
    layout->addLayout(teamRow);
    connect(teamView, &QPushButton::clicked, this, [this]() {
        if (m_teamViewHandler)
            m_teamViewHandler();
    });
    connect(m_shareTeam, &QPushButton::clicked, this, [this]() {
        const Snippet snippet = currentSnippet();
        if (m_currentId.isEmpty() || !snippet.isValid()) {
            setStatus(tr("先保存这个片段，再共享到团队。"));
            return;
        }
        if (m_teamShareHandler)
            m_teamShareHandler(snippet);
    });

    auto *buttons = new QHBoxLayout;
    auto *save = new QPushButton(tr("保存"), this);
    theme::styleButton(save, theme::ButtonVariant::Primary);
    buttons->addWidget(save);
    m_delete = new QPushButton(tr("删除"), this);
    theme::styleButton(m_delete, theme::ButtonVariant::Ghost);
    buttons->addWidget(m_delete);
    buttons->addStretch(1);
    m_insert = new QPushButton(tr("插入终端"), this);
    theme::styleButton(m_insert, theme::ButtonVariant::Secondary);
    buttons->addWidget(m_insert);
    auto *copy = new QPushButton(tr("复制命令"), this);
    theme::styleButton(copy, theme::ButtonVariant::Ghost);
    buttons->addWidget(copy);
    m_export = new QPushButton(tr("存到知识库…"), this);
    theme::styleButton(m_export, theme::ButtonVariant::Ghost);
    buttons->addWidget(m_export);
    auto *close = new QPushButton(tr("关闭"), this);
    theme::styleButton(close, theme::ButtonVariant::Ghost);
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(newButton, &QPushButton::clicked, this, &SnippetDialog::newSnippet);
    connect(save, &QPushButton::clicked, this, &SnippetDialog::saveCurrent);
    connect(m_delete, &QPushButton::clicked, this, &SnippetDialog::deleteCurrent);
    connect(m_insert, &QPushButton::clicked, this, &SnippetDialog::insertCurrent);
    connect(copy, &QPushButton::clicked, this, &SnippetDialog::copyCurrent);
    connect(m_export, &QPushButton::clicked, this, &SnippetDialog::exportCurrent);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0)
            return;
        loadSnippet(m_list->item(row)->data(Qt::UserRole).toString());
    });
    connect(m_search, &QLineEdit::textChanged, this, [this]() { reloadList(); });

    connect(m_store, &SnippetStore::changed, this, [this]() {
        const QString keep = m_currentId;
        reloadList();
        if (const int row = m_list->currentRow(); row >= 0)
            m_currentId = m_list->item(row)->data(Qt::UserRole).toString();
        else
            m_currentId = keep;
    });

    reloadList();
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
    else
        newSnippet();
    setStatus(QString());
}

void SnippetDialog::updateTeamButtons()
{
    if (m_shareTeam != nullptr)
        m_shareTeam->setEnabled(!m_currentId.isEmpty() && currentSnippet().isValid());
}

void SnippetDialog::setStatus(const QString &text)
{
    m_status->setText(text);
}

void SnippetDialog::reloadList()
{
    const QString filter = m_search != nullptr ? m_search->text().trimmed() : QString();
    const QString keep = m_currentId;
    m_list->clear();
    QVector<Snippet> snippets = m_store->snippets();
    std::sort(snippets.begin(), snippets.end(), [](const Snippet &a, const Snippet &b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    for (const Snippet &snippet : snippets) {
        if (!filter.isEmpty()) {
            const QString haystack = snippet.name + QLatin1Char('\n') + snippet.description + QLatin1Char('\n')
                                     + snippet.tags.join(QLatin1Char(' ')) + QLatin1Char('\n') + snippet.command;
            if (!haystack.contains(filter, Qt::CaseInsensitive))
                continue;
        }
        auto *item = new QListWidgetItem(snippetLabel(snippet), m_list);
        item->setData(Qt::UserRole, snippet.id);
        if (!snippet.description.isEmpty())
            item->setToolTip(snippet.description);
        if (snippet.id == keep)
            m_list->setCurrentItem(item);
    }
    const bool hasSelection = m_list->currentRow() >= 0;
    m_delete->setEnabled(hasSelection);
    m_insert->setEnabled(hasSelection || !m_name->text().trimmed().isEmpty());
    m_export->setEnabled(hasSelection);
}

void SnippetDialog::loadSnippet(const QString &id)
{
    const Snippet snippet = m_store->snippet(id);
    if (snippet.id.isEmpty())
        return;
    m_currentId = snippet.id;
    m_name->setText(snippet.name);
    m_tags->setText(snippet.tags.join(QLatin1Char(' ')));
    m_description->setText(snippet.description);
    m_command->setPlainText(snippet.command);
    setStatus(QString());
    m_delete->setEnabled(true);
    m_insert->setEnabled(true);
    m_export->setEnabled(true);
    updateTeamButtons();
}

void SnippetDialog::newSnippet()
{
    m_currentId.clear();
    m_list->clearSelection();
    m_list->setCurrentRow(-1);
    m_name->clear();
    m_tags->clear();
    m_description->clear();
    m_command->clear();
    setStatus(QString());
    m_delete->setEnabled(false);
    m_insert->setEnabled(false);
    m_export->setEnabled(false);
    updateTeamButtons();
    m_name->setFocus();
}

Snippet SnippetDialog::currentSnippet() const
{
    Snippet snippet;
    snippet.id = m_currentId;
    snippet.name = m_name->text().trimmed();
    snippet.description = m_description->text().trimmed();
    snippet.command = m_command->toPlainText();
    for (const QString &tag : m_tags->text().split(QRegularExpression(QStringLiteral("\\s+")),
                                                   Qt::SkipEmptyParts)) {
        if (!snippet.tags.contains(tag))
            snippet.tags.append(tag);
    }
    return snippet;
}

void SnippetDialog::saveCurrent()
{
    Snippet snippet = currentSnippet();
    if (!snippet.isValid()) {
        setStatus(tr("名称和命令都不能为空。"));
        return;
    }
    if (m_currentId.isEmpty()) {
        const QString id = m_store->add(snippet);
        if (id.isEmpty()) {
            setStatus(m_store->lastError());
            return;
        }
        m_currentId = id;
        setStatus(tr("已保存。"));
    } else if (!m_store->update(snippet)) {
        setStatus(m_store->lastError());
        return;
    } else {
        setStatus(tr("已保存。"));
    }
    reloadList();
}

void SnippetDialog::deleteCurrent()
{
    if (m_currentId.isEmpty())
        return;
    const Snippet snippet = m_store->snippet(m_currentId);
    if (snippet.id.isEmpty())
        return;
    if (QMessageBox::question(this, tr("删除片段"),
                              tr("要删除「%1」吗？本地删除，不影响已经存到知识库的内容。").arg(snippet.name),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
        != QMessageBox::Yes) {
        return;
    }
    m_store->remove(m_currentId);
    newSnippet();
    reloadList();
    setStatus(tr("已删除。"));
}

void SnippetDialog::insertCurrent()
{
    Snippet snippet = currentSnippet();
    if (!snippet.isValid()) {
        setStatus(tr("先保存这个片段（名称和命令都要填）。"));
        return;
    }
    QHash<QString, QString> values;
    if (!promptSnippetValues(snippet, this, &values))
        return;
    const QString rendered = renderSnippet(snippet.command, values);
    if (rendered.trimmed().isEmpty())
        return;
    if (m_insertHandler && m_insertHandler(rendered)) {
        setStatus(tr("已插入到终端输入行。"));
        accept();
    } else {
        setStatus(tr("当前没有可插入的终端，先切到一个终端标签。"));
    }
}

void SnippetDialog::copyCurrent()
{
    const Snippet snippet = currentSnippet();
    if (snippet.command.trimmed().isEmpty()) {
        setStatus(tr("命令还是空的。"));
        return;
    }
    QHash<QString, QString> values;
    if (!promptSnippetValues(snippet, this, &values))
        return;
    QApplication::clipboard()->setText(renderSnippet(snippet.command, values));
    setStatus(tr("已复制到剪贴板。"));
}

void SnippetDialog::exportCurrent()
{
    const Snippet snippet = m_store->snippet(m_currentId);
    if (snippet.id.isEmpty())
        return;
    if (!m_knowledgeBaseHandler) {
        setStatus(tr("没有接上知识库。"));
        return;
    }
    m_knowledgeBaseHandler(snippet);
    setStatus(tr("已存到知识库；在知识库里设置共享范围就能给团队看。"));
}
