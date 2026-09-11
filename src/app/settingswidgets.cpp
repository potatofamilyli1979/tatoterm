#include "app/settingswidgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include "style/theme.h"

namespace settingswidgets
{

namespace
{
// applyFontPreviewDelegate() 声明处的注释——这个委托只借 style 画背景/
// 选中态高亮(把 text 清空后照常 drawControl)，文字自己用 painter 手动画，
// 不再经过 QStyleSheetStyle 那一层会被全局 QSS font-family 覆盖的字体
// 解析。字体族名直接从这一项的显示文字(字体名字本身)构造——实测过(见
// 这一段改动的调试记录)QFontComboBox 内置模型并不会像预期那样把
// Qt::FontRole 填成每一项自己的字体，那个角色在这台 Qt6 上是空的；反倒是
// 每一项的文字本身就是完整的字体族名，直接拿去 setFamily() 最可靠，不依赖
// 版本相关的内部实现细节。
class FontPreviewItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        QFont itemFont = opt.font;
        itemFont.setFamily(index.data(Qt::DisplayRole).toString());

        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        const QString text = opt.text;
        opt.text.clear();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

        painter->save();
        painter->setFont(itemFont);
        painter->setPen(opt.palette.color(opt.state & QStyle::State_Selected ? QPalette::HighlightedText
                                                                               : QPalette::Text));
        const QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, text);
        painter->restore();
    }
};
} // namespace

void applyFontPreviewDelegate(QFontComboBox *combo)
{
    combo->view()->setItemDelegate(new FontPreviewItemDelegate(combo->view()));
}

QWidget *makeSettingsRow(QWidget *parent, const QString &name, const QString &hint, QWidget *control, bool dense)
{
    auto *row = new QWidget(parent);
    row->setAttribute(Qt::WA_StyledBackground, true);
    row->setObjectName(QStringLiteral("SettingsRow"));
    if (dense)
        row->setProperty("dense", true);

    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::kSpace4());

    auto *textColumn = new QWidget(row);
    auto *textLayout = new QVBoxLayout(textColumn);
    textLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(1);
    auto *nameLabel = new QLabel(name, textColumn);
    nameLabel->setObjectName(QStringLiteral("RowName"));
    textLayout->addWidget(nameLabel);
    if (!hint.isEmpty()) {
        auto *hintLabel = new QLabel(hint, textColumn);
        hintLabel->setObjectName(QStringLiteral("RowHint"));
        hintLabel->setWordWrap(true);
        textLayout->addWidget(hintLabel);
    }
    layout->addWidget(textColumn, 1);

    if (control != nullptr) {
        control->setParent(row);
        layout->addWidget(control, 0, Qt::AlignVCenter);
    }

    return row;
}

void markLastRow(QWidget *row)
{
    if (row == nullptr)
        return;
    row->setProperty("last", true);
    row->style()->unpolish(row);
    row->style()->polish(row);
}

QLabel *makeSectionHeading(QWidget *parent, const QString &text)
{
    auto *label = new QLabel(text, parent);
    label->setFont(theme::headingFont(12));
    // 设置搜索靠这个属性认出"小节标题"，把小节名算进它下面各行的可匹配文字
    // 里（见 app/settingssearch.cpp）。不用 objectName——qss 里已有
    // #SectionHeading 规则，套上会改变这些标题的外观。
    label->setProperty("settingsSection", true);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    return label;
}

QWidget *makeSegmented(QWidget *parent, const QStringList &labels, int currentIndex,
                        std::function<void(int)> onSelected)
{
    auto *container = new QWidget(parent);
    container->setAttribute(Qt::WA_StyledBackground, true);
    container->setObjectName(QStringLiteral("Segmented"));
    auto *layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *group = new QButtonGroup(container);
    group->setExclusive(true);
    for (int i = 0; i < labels.size(); ++i) {
        auto *button = new QToolButton(container);
        button->setText(labels.at(i));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setChecked(i == currentIndex);
        group->addButton(button, i);
        layout->addWidget(button);
        if (onSelected) {
            QObject::connect(button, &QToolButton::clicked, container, [onSelected, i]() { onSelected(i); });
        }
    }
    return container;
}

} // namespace settingswidgets
