#pragma once

#include <QWidget>

// 设置 · 外观——设计稿 8a/02。真正接生效的几项："跟随系统/浅色/深色"三选一
// (theme::setColorSchemeOverride())、缩放(theme::setZoomPercent()，只缩放
// 字体——theme::monoFont()/headingFont() 的 pointSize 参数 + QSS 里的
// font-size 声明，不碰面板宽度/窗口尺寸这类结构性常量)、界面字体
// (theme::setUiHeadingFontFamily()，只影响 headingFont() 那一路的候选族，
// 用 QFontComboBox 列这台机器真实安装的字体，不是手写候选列表)、中文字体
// (theme::setUiCjkFontFamily()，汉字按字符回退到这一款)、文档字体
// (theme::setUiDocumentFontFamily()，知识库里的文档正文都用这一款——编辑器的
// 普通模式与源码模式，以及团队共享那一边的只读正文；以前它们各用各的字体，
// 现在统一到 QSS 里 #EditorSource, #EditorPreview, #KbSharedBody 那条声明上)。
// 这几项都是
// "改动后需重启应用"，不做实时生效——旁边配了一个"立即重启应用"按钮直接
// 帮用户做这一步(这个应用默认"关闭窗口时"是最小化到托盘，光关窗口再打开
// 不会重新读 QSettings)。"信息密度"(紧凑/适中/宽松，缩放
// kSpace1/2/3/4/6/8 间距)这一轮做过又撤了——实测哪怕把缩放系数从 ±20%
// 加大到 ±35%，纯间距的可调空间本来就小，肉眼感知不到差异，已经整个
// 移除，不留一个"选了但看不出效果"的死功能，见 style/theme.h 里
// kSpace1() 声明处的注释。
class SettingsAppearancePage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsAppearancePage(QWidget *parent = nullptr);
};
