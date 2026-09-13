#pragma once

#include <QString>
#include <QStringList>
#include <functional>

class QWidget;
class QLabel;
class QFontComboBox;
class QScrollArea;

// 设置窗口 8 个分页共用的几个小工厂函数——"SettingsRow"(左名称+可选说明、
// 右一个控件，行高 44，最后一行去发线)和"Segmented"(2-4 项分段选择器)
// 这两种结构在设计稿 8a 里反复出现几十次，抽出来避免每个分页各写一份。
// objectName/动态属性照抄 design/TatoTerm_8a/design/qt/readme.md 的约定
// (SettingsRow/RowName/RowHint，动态属性 dense/last)，QSS 规则见
// assets/qss/tatoterm-{light,dark}.qss 的"设置窗口"一节。
namespace settingswidgets
{

// 一行设置条目：左侧 name(13.5px)+可选 hint(11px mono，60% 不透明)垂直排列、
// 占满剩余宽度，右侧放调用方传入的 control(不获得所有权变化，只是被
// reparent 进行内布局)。dense=true 对应设计稿"密集分页"的 40px 行高
// (这一轮 8 个分页都不用，保留参数是照抄 readme 的约定，不强行找一个用途)。
// 调用方自己在填完一组行之后对最后一行调用 markLastRow()，去掉底部发线。
QWidget *makeSettingsRow(QWidget *parent, const QString &name, const QString &hint, QWidget *control,
                          bool dense = false);

// 只有说明性文字、没有右侧控件的行(比如安全页顶部的密钥链状态条不是这个，
// 那个是独立卡片)——这一轮实际用不太上，保留是因为 makeSettingsRow 允许
// control=nullptr 时退化成这个形状，不需要单独一个函数。

void markLastRow(QWidget *row); // 设 last=true 动态属性 + repolish

// 分区标题："h6"字重 + 60% 不透明度，对应设计稿每个分区顶部的"启动"/"托盘
// 与窗口"这类小标题。
QLabel *makeSectionHeading(QWidget *parent, const QString &text);

// Segmented 分段控件——一排 checkable QToolButton 塞进 objectName=Segmented
// 的容器里，靠 QSS 的 #Segmented QToolButton:checked 规则画选中态(照抄
// connectionmanager/hostlistview.cpp 里现成的写法)。onSelected 在用户点选
// 新选项时调用(参数是选项下标)，currentIndex 传 -1 表示不预选。
QWidget *makeSegmented(QWidget *parent, const QStringList &labels, int currentIndex,
                        std::function<void(int)> onSelected);

// QFontComboBox 的下拉列表默认按"每一项用它自己的字体"渲染(这样才能预览
// "这个字体长什么样")，但项目全局 QSS 在 QWidget 选择器上写了 font-family
// (assets/qss/tatoterm-{light,dark}.qss 顶部)——QStyleSheetStyle 画 item
// view 文字时只要控件命中过带 font-family 的规则就会用规则解析出的字体
// 覆盖每一项自带的 Qt::FontRole，下拉列表里不管哪个字体名字都显示成 QSS
// 里那一种字体，"预览"名存实亡。调这个函数换上一个绕开 QSS 字体解析的
// 委托，恢复"各自本来的样子"这个效果——外观页"界面字体"、终端页"字体与
// 字号"两处 QFontComboBox 都要调。
void applyFontPreviewDelegate(QFontComboBox *combo);

// "改动后需重启应用"那一行：左边一句说明、右边一个"立即重启应用"按钮。
// 外观页（缩放/界面字体）和通用页（界面语言）共用——这两处的生效条件完全
// 一样：应用默认"关窗口=最小化到托盘"，光关窗口再打开不会重新构造任何
// widget，更不会重读 QSettings，必须真的整个进程重启。按钮做的事就是
// "先 startDetached 起新进程、再退出当前进程"（顺序不能反：当前进程先退出
// 触发的托盘图标消失/资源清理可能跟新进程抢注册），跟托盘菜单"退出
// TatoTerm"是同一种"不逐条确认活动会话"的退出方式——用户点这个按钮就是
// 明确要重启，语义上跟点托盘退出没区别。
QWidget *makeRestartRow(QWidget *parent, const QString &hint);

// 把一个分页套进可滚动容器，返回的就是要塞进 QStackedWidget 的那个 widget。
//
// 为什么需要：卡片尺寸是设计稿定死的 960×660（settingsdialog.cpp），减掉 38px
// 标题栏，右侧正文区只剩下 621px 高，而实测各分页的**最小**高度（测试里加载真实
// QSS 量的，见 tools/unit-tests/settings_layout.cpp）是：通用 648、外观 408、
// 终端 479、远程桌面 720、快捷键 194、账号与同步 616、安全与密钥链 399、关于 454。
// QStackedWidget 对放不下的页面不报错，它直接把页面压到 622：布局把行距和说明
// 文字往下压，看起来就是"内容太多、全挤在一起"。
//
// 所以不靠"把卡片加高"（726 还只是当前这一页，而且 660 是设计稿尺寸，再高在
// 768 行的笔记本屏上去掉标题栏/任务栏只剩约 700 就装不下），改成**每页各自
// 滚动**：加上 setWidgetResizable(true) 之后，页面被撑到 max(视口尺寸, 自身最小
// 高度)，所以放得下的页面根本不会出现滚动条（内容照旧自适应、内部表格也能占满），
// 只有真放不下时才横向/纵向出滚动条。
QScrollArea *wrapScrollablePage(QWidget *page, QWidget *parent = nullptr);

// 取回里面真正的那一页（没套滚动容器就原样返回）。设置搜索要的是页面本身：
// 拿到的若是 QScrollArea，它的 layout 里只有视口，"这一页有哪些小节"就推不出来。
QWidget *pageContent(QWidget *maybeScrollArea);

} // namespace settingswidgets
