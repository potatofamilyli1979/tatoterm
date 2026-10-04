#pragma once

#include <QDialog>

class QVBoxLayout;
class QLabel;

// 弹窗共享的无边框卡片 chrome——1px 发线边框 + 阴影 + 一条 38px 自绘标题栏
// (标题文字跟着 windowTitle() 走，右侧一个关闭按钮)，跟主窗口
// (app/sessionwindow.h)是同一套无边框窗口手法；弹窗都是固定宽度、高度随
// 内容走，不需要边缘拖拽缩放那一套，比主窗口简单。
//
// 子类把原来"自己在 this 上新建根 QVBoxLayout"的那一行，换成问
// bodyLayout() 要布局，其余内容搭建代码不用变；标题该怎么设还是照旧调
// setWindowTitle()(包括运行时中途改标题，比如 ConnectionDialog 从"新建"切
// 到"编辑")，标题栏文字通过监听 QEvent::WindowTitleChange 自动跟着换，不需
// 要子类多做什么。
class FramelessDialog : public QDialog
{
    Q_OBJECT

public:
    explicit FramelessDialog(QWidget *parent = nullptr);

protected:
    QVBoxLayout *bodyLayout() const { return m_bodyLayout; }
    void changeEvent(QEvent *event) override;
    // 窗口投影画在这里(theme::paintWindowShadow)：不能用
    // QGraphicsDropShadowEffect，见那个函数的注释。
    void paintEvent(QPaintEvent *event) override;

private:
    QLabel *m_titleLabel = nullptr;
    QVBoxLayout *m_bodyLayout = nullptr;
};
