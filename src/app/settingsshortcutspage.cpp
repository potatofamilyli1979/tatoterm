#include "app/settingsshortcutspage.h"

#include <QCoreApplication>
#include <QAbstractItemView>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <functional>

#include "app/shortcutcapturedialog.h"
#include "app/shortcutdisplay.h"
#include "app/shortcutregistry.h"
#include "app/settingswidgets.h"
#include "style/theme.h"

namespace
{
// 跟 settingssecuritypage.cpp 的 ClickableLabel 同一个手法——可点击的
// QLabel，塞进表格单元格当"按键 tag"/"重置"链接用。
class ClickableLabel : public QLabel
{
public:
    ClickableLabel(const QString &text, QWidget *parent) : QLabel(text, parent) { setCursor(Qt::PointingHandCursor); }
    std::function<void()> onClick;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
        QLabel::mousePressEvent(event);
    }
};

// 这行提示是**静态初始化期**就要用的值，不能写成全局 const QString + tr()：
// 那时候 QApplication 还没建、翻译器还没装，而且匿名命名空间里的自由函数也没有
// tr() 的上下文（这个项目在别的设置项上踩过静态初始化顺序的坑）。改成运行时
// 求值的函数。
QString footerHintIdle()
{
    return QCoreApplication::translate("SettingsShortcutsPage", "Backspace 清除绑定 · Esc 取消录入");
}

QLabel *makeKeyTag(QWidget *parent, const QString &text, bool outline = false)
{
    auto *label = new QLabel(text, parent);
    label->setProperty("tag", outline ? QStringLiteral("outline") : QStringLiteral("neutral"));
    label->setProperty("mono", true);
    label->setAlignment(Qt::AlignCenter);
    return label;
}

// Ctrl+1..8 不接 registry(见 shortcutregistry.h/settingsshortcutspage.h
// 类注释)，这里手写一条固定展示行，插在窗口级动作之后、终端动作之前——
// 跟真实动作清单的顺序一致(shortcutregistry.cpp 的 window.* 8 条排完接
// terminal.*)。
struct DisplayRow
{
    QString id; // 空 = 不接 registry 的纯展示行(目前只有 Ctrl+1..8 这一条)
    QString label;
    QString scope;
    bool editable = false;
};

QVector<DisplayRow> buildDisplayRows()
{
    QVector<DisplayRow> rows;
    for (const ShortcutRegistry::ActionDef &def : ShortcutRegistry::instance().actions()) {
        rows.append(DisplayRow{def.id, def.label, def.scope, def.editable});
        if (def.id == QStringLiteral("window.fullscreenToggle")) {
            rows.append(DisplayRow{QString(),
                                   QCoreApplication::translate("SettingsShortcutsPage", "切换到第 N 个会话 tab"),
                                   QCoreApplication::translate("SettingsShortcutsPage", "窗口"), false});
        }
    }
    return rows;
}
} // namespace

SettingsShortcutsPage::SettingsShortcutsPage(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace3());

    auto *filterRow = new QHBoxLayout();
    filterRow->setContentsMargins(0, 0, 0, 0);
    filterRow->setSpacing(theme::kSpace2());
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("搜索动作或按键"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &) { applyFilter(); });
    filterRow->addWidget(m_search, 1);
    m_scopeFilter = settingswidgets::makeSegmented(
        this, {tr("全部"), tr("窗口"), tr("终端"), tr("远程桌面"),
               tr("知识库")},
        0, [this](int index) {
            m_scopeFilterIndex = index;
            applyFilter();
        });
    filterRow->addWidget(m_scopeFilter);
    root->addLayout(filterRow);

    m_conflictBar = new QWidget(this);
    m_conflictBar->setObjectName(QStringLiteral("ConflictBar"));
    m_conflictBar->setAttribute(Qt::WA_StyledBackground, true);
    auto *conflictLayout = new QHBoxLayout(m_conflictBar);
    conflictLayout->setContentsMargins(0, 0, 0, 0);
    m_conflictLabel = new QLabel(m_conflictBar);
    conflictLayout->addWidget(m_conflictLabel);
    m_conflictBar->setVisible(false);
    root->addWidget(m_conflictBar);

    m_table = new QTableWidget(0, 4, this);
    m_table->setObjectName(QStringLiteral("ShortcutTable"));
    m_table->setHorizontalHeaderLabels(
        {tr("动作"), tr("按键"), tr("作用域"), QString()});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_table->setColumnWidth(1, 170);
    m_table->setColumnWidth(2, 100);
    m_table->setColumnWidth(3, 60);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setFocusPolicy(Qt::NoFocus);
    root->addWidget(m_table, 1);

    auto *footer = new QHBoxLayout();
    auto *hint = new QLabel(footerHintIdle(), this);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(QStringLiteral("color: %1; font-family: 'IBM Plex Mono', monospace; font-size: 11px;")
                                 .arg(theme::cssRgba(theme::textAlpha(55))));
    });
    footer->addWidget(hint);
    footer->addStretch(1);
    auto *exportButton = new QPushButton(tr("导出"), this);
    theme::styleButton(exportButton, theme::ButtonVariant::Ghost);
    connect(exportButton, &QPushButton::clicked, this, &SettingsShortcutsPage::handleExport);
    footer->addWidget(exportButton);
    auto *resetAllButton = new QPushButton(tr("全部恢复默认"), this);
    theme::styleButton(resetAllButton, theme::ButtonVariant::Secondary);
    connect(resetAllButton, &QPushButton::clicked, this, &SettingsShortcutsPage::handleResetAll);
    footer->addWidget(resetAllButton);
    root->addLayout(footer);

    connect(&ShortcutRegistry::instance(), &ShortcutRegistry::shortcutChanged, this,
            [this](const QString &, const QKeySequence &) { rebuildTable(); });

    rebuildTable();
}

void SettingsShortcutsPage::rebuildTable()
{
    m_conflictBar->setVisible(false);

    const QVector<DisplayRow> rows = buildDisplayRows();
    m_table->setRowCount(rows.size());
    auto &registry = ShortcutRegistry::instance();

    for (int i = 0; i < rows.size(); ++i) {
        const DisplayRow &row = rows.at(i);
        m_table->setItem(i, 0, new QTableWidgetItem(row.label));

        const bool isFixedRow = row.id.isEmpty();
        const QKeySequence keys = isFixedRow ? QKeySequence() : registry.current(row.id);
        const bool editable = !isFixedRow && row.editable;

        if (editable) {
            auto *tag = new ClickableLabel(QString(), m_table);
            tag->setProperty("tag", QStringLiteral("neutral"));
            tag->setProperty("mono", true);
            tag->setAlignment(Qt::AlignCenter);
            tag->setText(shortcutDisplayText(keys));
            const QString actionId = row.id;
            tag->onClick = [this, actionId]() { beginCapture(actionId); };
            m_table->setCellWidget(i, 1, tag);
        } else {
            // 远程桌面固定键位 fixedKeys 是空的(它们的真实值不经过
            // registry，直接展示 registry 里登记的 defaultSeq 即可——见
            // buildDisplayRows()，非固定的 Ctrl+1..8 那一行才会用到
            // row.fixedKeys 字面量)。
            const QString text = isFixedRow ? tabSwitchShortcutText() : shortcutDisplayText(keys);
            m_table->setCellWidget(i, 1, makeKeyTag(m_table, text));
        }

        auto *scopeItem = new QTableWidgetItem(row.scope);
        scopeItem->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_table->setItem(i, 2, scopeItem);

        if (!editable) {
            auto *fixedLabel = new QLabel(tr("固定"), m_table);
            fixedLabel->setAlignment(Qt::AlignCenter);
            theme::styleDynamic(fixedLabel, [fixedLabel]() {
                fixedLabel->setStyleSheet(
                    QStringLiteral("color: %1; font-size: 11px;").arg(theme::cssRgba(theme::textAlpha(45))));
            });
            m_table->setCellWidget(i, 3, fixedLabel);
        } else if (registry.isCustomized(row.id)) {
            auto *resetLabel = new ClickableLabel(tr("重置"), m_table);
            resetLabel->setAlignment(Qt::AlignCenter);
            resetLabel->setProperty("accentText", true);
            const QString actionId = row.id;
            resetLabel->onClick = [actionId]() { ShortcutRegistry::instance().resetToDefault(actionId); };
            m_table->setCellWidget(i, 3, resetLabel);
        } else {
            auto *dashLabel = new QLabel(QStringLiteral("—"), m_table);
            dashLabel->setAlignment(Qt::AlignCenter);
            theme::styleDynamic(dashLabel, [dashLabel]() {
                dashLabel->setStyleSheet(
                    QStringLiteral("color: %1; font-size: 11px;").arg(theme::cssRgba(theme::textAlpha(35))));
            });
            m_table->setCellWidget(i, 3, dashLabel);
        }

        // 显式定死行高，不指望 resizeRowsToContents() 量出正确的值——
        // #ShortcutCapture 那个 QKeySequenceEdit 是纯 QWidget(不是
        // QLineEdit)，QSS 的 min-height 不保证会被 Qt 的样式表引擎计入
        // sizeHint()，实测 resizeRowsToContents() 量出来的行高不够高，
        // 录入态的下边缘还是被裁掉。32px comfortably 装得下 tag 展示态
        // (~20px)和 #ShortcutCapture 的录入态(QSS min-height 28px)。
        m_table->setRowHeight(i, 32);
    }

    applyFilter();
}

void SettingsShortcutsPage::applyFilter()
{
    const QString needle = m_search->text().trimmed();
    static const QVector<QString> kScopeLabels = {QString(), tr("窗口"), tr("终端"),
                                                   tr("远程桌面"), tr("知识库")};
    const QString scopeNeedle = m_scopeFilterIndex > 0 ? kScopeLabels.at(m_scopeFilterIndex) : QString();

    for (int i = 0; i < m_table->rowCount(); ++i) {
        const bool scopeMatches = scopeNeedle.isEmpty() || m_table->item(i, 2)->text() == scopeNeedle;
        bool textMatches = needle.isEmpty() || m_table->item(i, 0)->text().contains(needle, Qt::CaseInsensitive);
        if (!textMatches) {
            if (auto *widget = m_table->cellWidget(i, 1)) {
                if (auto *label = qobject_cast<QLabel *>(widget))
                    textMatches = label->text().contains(needle, Qt::CaseInsensitive);
            }
        }
        m_table->setRowHidden(i, !(scopeMatches && textMatches));
    }
}

void SettingsShortcutsPage::beginCapture(const QString &actionId)
{
    const ShortcutRegistry::ActionDef def = ShortcutRegistry::instance().actionDef(actionId);
    ShortcutCaptureDialog dialog(def.label, ShortcutRegistry::instance().current(actionId), this);
    if (dialog.exec() != QDialog::Accepted)
        return; // 用户取消(Esc/点了"取消")，表格里的值原样没动，不需要 rebuildTable()

    const QKeySequence seq = dialog.resultSequence();
    if (!ShortcutRegistry::instance().setCurrent(actionId, seq)) {
        const QString conflictId = ShortcutRegistry::instance().findConflict(seq, actionId);
        if (!conflictId.isEmpty())
            showConflict(conflictId);
        // 被拒绝的情况下 registry 里的值没变，表格也不需要刷新。
    }
    // 成功的情况由 shortcutChanged 的连接触发 rebuildTable()。
}

void SettingsShortcutsPage::showConflict(const QString &conflictActionId)
{
    const ShortcutRegistry::ActionDef def = ShortcutRegistry::instance().actionDef(conflictActionId);
    m_conflictLabel->setText(
        tr("此按键已绑定到「%1」，未保存。").arg(def.id.isEmpty() ? conflictActionId : def.label));
    m_conflictBar->setVisible(true);
}

void SettingsShortcutsPage::handleExport()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("导出快捷键"),
                                                        QStringLiteral("tatoterm-shortcuts.json"),
                                                        QStringLiteral("JSON (*.json)"));
    if (path.isEmpty())
        return;

    QJsonObject obj;
    auto &registry = ShortcutRegistry::instance();
    for (const ShortcutRegistry::ActionDef &def : registry.actions()) {
        if (def.editable)
            obj.insert(def.id, registry.current(def.id).toString(QKeySequence::PortableText));
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, tr("导出快捷键"), tr("写入文件失败：%1").arg(file.errorString()));
        return;
    }
    file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

void SettingsShortcutsPage::handleResetAll()
{
    const auto answer = QMessageBox::question(
        this, tr("全部恢复默认"),
        tr("将把全部可自定义的快捷键恢复成默认绑定，此操作不可撤销，确定继续吗？"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    ShortcutRegistry::instance().resetAllToDefault();
}
