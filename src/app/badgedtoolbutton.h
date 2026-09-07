#pragma once

#include <QToolButton>

// 图标栏按钮的角标绘制——从 connectionmanagerview.cpp 里原来私有的匿名命名空间
// 类提出来，供账号/消息/知识库/升级几个入口共用(见
// design/TatoTerm_7/TatoTerm UI v2.dc.html 7a 节"01 图标栏"的角标语义说明)。
// 两种角标互斥："数字"表示待处理条数(消息未读数、账号待同步数)，"小方块"表示
// 有变化但不必计数(知识库有未同步文档、有新版本可升级)；同一个图标不会同时
// 出现两种，paintEvent() 里按"先数字后方块"的优先级只画一种。
class BadgedToolButton : public QToolButton
{
    Q_OBJECT

public:
    using QToolButton::QToolButton;

    // count<=0 视为"没有数字角标"，同时清掉方块角标。
    void setBadgeCount(int count);
    // 方块角标开关；打开时清掉数字角标。
    void setBadgeDot(bool on);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_badgeCount = 0;
    bool m_badgeDot = false;
};
