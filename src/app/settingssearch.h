#pragma once

#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

class QStackedWidget;
class QWidget;

// 设置窗口的全文搜索。原来那个搜索框只按**分页名称**过滤左侧导航——搜
// "剪贴板"什么也找不到，因为没有一个分页叫这个名字。现在搜的是每个分页里
// 实际出现的文字：行名、行说明、复选框/按钮文字、下拉选项、tooltip、
// 快捷键表里的动作名。
//
// **每次搜索现走一遍控件树**，不在构造时建静态索引：有些行会按条件显隐、
// 有些文字（比如共享目录路径）会在用户操作后变化，静态索引会过期。8 个分页
// 加起来几百个控件，每敲一个字走一遍谈不上开销。
struct SettingsSearchHit
{
    int pageIndex = -1;
    QString pageName;
    // 结果列表里显示在"分页 › "后面的那段名字。
    QString title;
    // 要高亮的控件。为空表示命中的是分页名本身，只需切过去。
    QPointer<QWidget> target;
    // target 是快捷键表时，命中的是哪一行。
    int tableRow = -1;
};

namespace settingssearch
{
// needle 按空白切成几个词，**每个词都要出现**（不要求连续）。分页名和控件
// 所属**小节标题**也算在可匹配文字里——"音频重定向"那个复选框自己的文字里
// 没有 RDP，RDP 只写在小节标题"RDP · FreeRDP 3"上；不算小节的话
// "rdp 音频" 这种搜法永远落空。
QVector<SettingsSearchHit> search(const QStackedWidget *stack, const QStringList &pageNames,
                                  const QString &needle);

// 设/清动态属性 highlight 并重新套样式（qss 里 [highlight="true"] 那几条）。
void setHighlighted(QWidget *widget, bool on);
} // namespace settingssearch
