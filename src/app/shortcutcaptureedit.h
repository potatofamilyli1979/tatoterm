#pragma once

#include <QKeySequenceEdit>

// QKeySequenceEdit 的薄子类，专给"设置 · 快捷键"页的录入态用——按键单元格
// 点了就换成这个控件(见 settingsshortcutspage.cpp)。加两条基类没有的语义：
// 单独按 Backspace = 清除绑定(不能让 Backspace 本身被录成某个动作的快捷键，
// 那样在终端场景是灾难)，单独按 Escape = 取消录入、退回原值。这两条按键
// 都不转发给基类处理(不会被当成"新按键"录进序列里)，其余按键正常走
// QKeySequenceEdit 自己的多 chord 录入逻辑，收到第一个非纯修饰键的 chord
// 就当作"录完了"直接 emit committed()——这个项目所有真实动作都是单一组合
// 键，不需要等满 QKeySequenceEdit 支持的 4 个 chord。
class ShortcutCaptureEdit : public QKeySequenceEdit
{
    Q_OBJECT

public:
    explicit ShortcutCaptureEdit(QWidget *parent = nullptr);

signals:
    void committed(const QKeySequence &seq); // 确认要保存的新值，可能是空(=清除绑定)
    void cancelled();                        // 退回录入前的值，调用方负责把单元格换回展示态

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    bool m_settled = false; // committed()/cancelled() 已经 emit 过一次，focusOutEvent() 不用再补发 cancelled()
};
