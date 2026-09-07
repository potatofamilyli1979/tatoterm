#include "app/conflictdialog.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "style/theme.h"

ConflictDialog::ConflictDialog(const QVector<SyncClient::ConflictItem> &items, QWidget *parent)
    : FramelessDialog(parent), m_items(items)
{
    setWindowTitle(QStringLiteral("同步冲突"));
    setFixedWidth(480);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace3());
    layout->setSpacing(theme::kSpace3());

    auto *heading = new QLabel(QStringLiteral("%1 处冲突需要确认").arg(items.size()), this);
    heading->setFont(theme::headingFont(15));
    layout->addWidget(heading);

    auto *hint = new QLabel(
        QStringLiteral("云端与本机在上次同步后都发生了修改，云端版本已经生效。选择保留云端的结果，还是"
                       "改回本机版本(下次同步会把它推回服务端)。"),
        this);
    hint->setWordWrap(true);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(QStringLiteral("font-size: 13px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    layout->addWidget(hint);

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setMaximumHeight(320);
    auto *listHost = new QWidget(scrollArea);
    auto *listLayout = new QVBoxLayout(listHost);
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->setSpacing(theme::kSpace3());

    for (const SyncClient::ConflictItem &item : items) {
        auto *row = new QWidget(listHost);
        row->setObjectName(QStringLiteral("ChoiceCard")); // 复用外观页"主题卡片"那套卡片描边样式
        row->setAttribute(Qt::WA_StyledBackground, true);
        auto *rowLayout = new QVBoxLayout(row);
        rowLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
        rowLayout->setSpacing(theme::kSpace2());

        auto *titleLabel = new QLabel(QStringLiteral("%1 · %2").arg(item.categoryLabel, item.itemLabel), row);
        titleLabel->setFont(theme::headingFont(12));
        rowLayout->addWidget(titleLabel);

        auto *summaryRow = new QHBoxLayout();
        auto *localSummary = new QLabel(QStringLiteral("本机：%1").arg(item.localSummary), row);
        auto *remoteSummary = new QLabel(QStringLiteral("云端：%1").arg(item.remoteSummary), row);
        theme::styleDynamic(localSummary, [localSummary]() {
            localSummary->setStyleSheet(
                QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
        });
        theme::styleDynamic(remoteSummary, [remoteSummary]() {
            remoteSummary->setStyleSheet(
                QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
        });
        summaryRow->addWidget(localSummary, 1);
        summaryRow->addWidget(remoteSummary, 1);
        rowLayout->addLayout(summaryRow);

        auto *choiceRow = new QHBoxLayout();
        auto *group = new QButtonGroup(row);
        auto *keepCloudRadio = new QRadioButton(QStringLiteral("保留云端"), row);
        keepCloudRadio->setChecked(true); // 默认——云端版本已经生效，跟现有行为(静默覆盖)保持一致
        auto *keepLocalRadio = new QRadioButton(QStringLiteral("改回本机"), row);
        group->addButton(keepCloudRadio);
        group->addButton(keepLocalRadio);
        choiceRow->addWidget(keepCloudRadio);
        choiceRow->addWidget(keepLocalRadio);
        choiceRow->addStretch(1);
        rowLayout->addLayout(choiceRow);

        m_rowGroups << group;
        m_keepLocalRadios << keepLocalRadio;
        listLayout->addWidget(row);
    }
    listLayout->addStretch(1);
    scrollArea->setWidget(listHost);
    layout->addWidget(scrollArea);

    auto *footer = new QHBoxLayout();
    auto *keepCloudAllButton = new QPushButton(QStringLiteral("全部用云端"), this);
    theme::styleButton(keepCloudAllButton, theme::ButtonVariant::Ghost);
    connect(keepCloudAllButton, &QPushButton::clicked, this, [this]() { setAllRows(false); });
    footer->addWidget(keepCloudAllButton);
    auto *keepLocalAllButton = new QPushButton(QStringLiteral("全部用本机"), this);
    theme::styleButton(keepLocalAllButton, theme::ButtonVariant::Secondary);
    connect(keepLocalAllButton, &QPushButton::clicked, this, [this]() { setAllRows(true); });
    footer->addWidget(keepLocalAllButton);
    footer->addStretch(1);
    auto *applyButton = new QPushButton(QStringLiteral("应用所选"), this);
    theme::styleButton(applyButton, theme::ButtonVariant::Primary);
    connect(applyButton, &QPushButton::clicked, this, [this]() {
        applySelections();
        accept();
    });
    footer->addWidget(applyButton);
    layout->addLayout(footer);
}

void ConflictDialog::setAllRows(bool keepLocal)
{
    for (QRadioButton *radio : m_keepLocalRadios)
        radio->setChecked(keepLocal);
}

void ConflictDialog::applySelections()
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_keepLocalRadios.at(i)->isChecked())
            m_items.at(i).keepLocal();
        // "保留云端"不需要做任何事——云端版本在 push 响应处理阶段已经生效了。
    }
}
