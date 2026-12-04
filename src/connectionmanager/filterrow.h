#pragma once

#include <QWidget>

// 一行"名字 + 右对齐计数"的可点击行，选中态实心 accent 底。分组面板
// (GroupPanel)和以后详情面板里的类似列表都用得到这个模式，抽成一个小
// 组件而不是到处拼 QHBoxLayout+两个 QLabel，选中/悬停样式只用维护一处。
class FilterRow : public QWidget
{
    Q_OBJECT

public:
    explicit FilterRow(const QString &text, QWidget *parent = nullptr);

    void setCount(int count); // 负数 = 不显示计数
    // 计数文字改用强调色(accent700 语义)——知识库"待同步"这一行用得到，
    // 默认关闭，跟原来的行为完全一致。
    void setCountAccent(bool accent);
    void setSelected(bool selected);
    void setIndent(int px); // 嵌套分组用，0 = 顶层
    bool isSelected() const { return m_selected; }
    // 是否画折叠箭头(▾/▸)——只有带子分组的分组行才传 true。不管这一行
    // 本身要不要画箭头，文字起始位置都统一预留箭头的宽度，同一层级的
    // 行(有子/无子)文字才能对齐，不会一个缩进一个不缩进。
    void setCollapsible(bool collapsible);
    void setCollapsed(bool collapsed);
    bool isCollapsed() const { return m_collapsed; }

signals:
    void clicked();
    // 上下方向键：把焦点交给分组面板里的上一行/下一行（delta = -1/+1）。
    void moveFocus(int delta);
    // 点在箭头范围内——只切换折叠状态，不当成"选中这一行"处理(点箭头
    // 展开/收起子分组时，不应该把筛选器切到这个分组上)。
    void collapseToggled();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRect arrowRect() const;

    QString m_text;
    int m_count = -1;
    bool m_countAccent = false;
    int m_indent = 0;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_collapsible = false;
    bool m_collapsed = false;
};
