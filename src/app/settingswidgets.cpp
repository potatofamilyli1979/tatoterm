#include "app/settingswidgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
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

QWidget *makeRestartRow(QWidget *parent, const QString &hint)
{
    auto *row = new QWidget(parent);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::kSpace2());

    auto *hintLabel = new QLabel(hint, row);
    theme::styleDynamic(hintLabel, [hintLabel]() {
        hintLabel->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    layout->addWidget(hintLabel, 1);

    // 命名空间里的函数没有 tr()，用 QCoreApplication::translate() 显式给上下文。
    auto *restartButton =
        new QPushButton(QCoreApplication::translate("settingswidgets", "立即重启应用"), row);
    theme::styleButton(restartButton, theme::ButtonVariant::Secondary);
    QObject::connect(restartButton, &QPushButton::clicked, row, []() {
        // 先 startDetached() 排好下一个进程，再退出当前这个，不能反过来——
        // 反过来的话当前进程退出触发的托盘图标消失/资源清理，可能跟新进程抢
        // 注册单实例之类的资源。跟托盘菜单"退出 TatoTerm"是同一种"不逐条
        // 确认活动会话"的退出方式（见头文件里的说明）。
        QProcess::startDetached(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1));
        QCoreApplication::quit();
    });
    layout->addWidget(restartButton);
    return row;
}

QScrollArea *wrapScrollablePage(QWidget *page, QWidget *parent)
{
    auto *area = new QScrollArea(parent);
    area->setFrameShape(QFrame::NoFrame);
    // 内容比视口矮时把页面撑满视口（快捷键页那张表靠这个占满高度，不会被
    // 压成一条），比视口高时页面长到自己的最小高度、由滚动区接管。
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 视口默认按 QPalette::Base 自绘底色，会把外面 #SettingsPane 的底色盖掉
    // （两块颜色不一样，一眼能看出来）。关掉自绘，底色继续由 #SettingsPane 画。
    area->viewport()->setAutoFillBackground(false);
    area->setWidget(page); // 这一句会把 page reparent 进视口
    return area;
}

QWidget *pageContent(QWidget *maybeScrollArea)
{
    if (auto *area = qobject_cast<QScrollArea *>(maybeScrollArea))
        return area->widget();
    return maybeScrollArea;
}

} // namespace settingswidgets
