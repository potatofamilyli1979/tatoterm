#pragma once

#include <QLayout>
#include <QLayoutItem>
#include <QWidget>

namespace layoututils
{

// 清空一个布局里的控件（keepTrailingCount 指定末尾保留几项，通常是 1，用来
// 留住列表底部那个 addStretch）。
//
// **控件用 deleteLater() 而不是 delete。** 这几个面板的重建（rebuildRows()）
// 会被信号链间接触发，而信号链的起点常常就是这些控件自己——典型链条：
//
//   用户点某一行 -> FilterRow::mousePressEvent 发出 clicked
//     -> selectFilter() -> emit filterChanged
//     -> 上层某个槽里做了会导致数据变化的事（比如焦点离开编辑器标题框触发
//        QLineEdit::editingFinished -> save() -> documentSaved）
//     -> 面板 reload() -> rebuildRows()
//     -> delete 掉刚才那一行
//   -> 事件分发继续跑在已经析构的 FilterRow 上 -> use-after-free 崩溃
//
// 立即 delete 一个"自己的事件还在栈上"的 QWidget 是 Qt 里的经典坑。
// deleteLater() 把析构推迟到事件分发完全展开之后，整类问题一次性消掉。
//
// 光 deleteLater() 还不够：控件仍然是父面板的子控件，在被真正销毁之前还会
// 照原来的几何位置画出来，跟新建的那批叠在一起闪一下。所以先 hide() 再
// setParent(nullptr) 把它摘出控件树（顺序不能反——先 setParent(nullptr) 会让
// 它短暂变成一个顶层窗口闪出来），最后才 deleteLater()。
inline void clearLayout(QLayout *layout, int keepTrailingCount = 0)
{
    if (layout == nullptr)
        return;
    while (layout->count() > keepTrailingCount) {
        QLayoutItem *item = layout->takeAt(0);
        if (item == nullptr)
            break;
        if (QWidget *w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }
}

} // namespace layoututils
