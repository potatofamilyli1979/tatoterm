#pragma once

#include <QWidget>

// 设置 · 终端——设计稿 8a/03。这是 Phase 6d 计划里"性价比最高的一页"：
// QTermWidget 本身 API 齐全，只是以前 terminal/terminalsessionbase.cpp 全部
// 硬编码字面量，这一页负责把用户在这里改的值写进 QSettings 的 terminal/
// 域，terminalsessionbase.cpp 的构造函数改成优先读这些值(见其
// settingsTerminalFont()等辅助函数)。新开的 tab 才会应用新设置，已经开着
// 的 tab 不动态跟着变(计划验证方式里明确认可的惯例)。
//
// 铃声(关闭/视觉/声音)只持久化选择、不接实际渲染——QTermWidget 没有对应的
// 铃声模式 setter，只有一个 bell(QString) 信号，接"视觉闪烁"/"播放声音"
// 需要新写渲染逻辑，这轮范围之外(计划原文允许"最多顺手接一下现成信号，否则
// 跳过")。字体行距/连字(ligatures)整行省略——QTermWidget 没有确认过的对应
// API，计划里这两项本来就标了"没有现成默认值机制可延伸"。
class SettingsTerminalPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsTerminalPage(QWidget *parent = nullptr);
};
