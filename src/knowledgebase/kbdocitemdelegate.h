#pragma once

#include <QStyledItemDelegate>

// 文档行的绘制——移植自 /home/david/MdNote/src/SidebarItemDelegate(标题+摘要
// 两行，delegate 而不是逐行 widget，为了能扛住文档很多的场景，跟本项目
// HostListView 的 HoverRowDelegate 是同一个理由)。跟原版的差异：去掉"收藏"星标
// (知识库这轮没有收藏概念)，加右上角 5×5 待同步实心方块(UnsyncedRole)，颜色
// 全部换成 theme:: 取值(不是 mdnote 那种传入 SidebarColors 结构体的方式，本项目
// 约定每次 paint 直接读 theme:: 当前值)。
class KbDocItemDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit KbDocItemDelegate(QObject *parent = nullptr);

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};
