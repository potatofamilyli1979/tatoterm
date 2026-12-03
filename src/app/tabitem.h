#pragma once

#include <QWidget>

class QTimer;

// 一个 tab 的可视化表示——TabBar 管理一串 TabItem。分两种 Kind：
// Connection(固定最左、不可关闭，激活/非激活时宽度不同)和 Session(协议
// tab，宽度在 kSessionTabMinWidth/kSessionTabMaxWidth 之间，关闭按钮只在
// 激活或悬停时显示)。尺寸/间距规则见 style/theme.h 和设计稿"尺寸标注"4a
// 的"02 tab 细节"一节。
class TabItem : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { Connection, Session };

    explicit TabItem(Kind kind, QWidget *parent = nullptr);

    void setProtocolCode(const QString &code);
    void setTitleText(const QString &text);
    // 发行版图标（os-release 的 ID，见 core/hostfacts.h）。空字符串 = 不画，
    // 协议码和标题之间就少占那 20px。SSH/本地终端有这个，远程桌面暂时没有。
    void setOsIcon(const QString &osId);
    void setActive(bool active);
    void setConnected(bool connected);       // 5x5 圆点
    void setStatusText(const QString &text); // 非空时覆盖圆点，比如"重连中"
    // 曾经用于把连接 tab 收起成"只剩图标"。改成品牌字标之后不再收起，
    // 现在是空实现，见 .cpp。TabBar 还在调，先留着签名。
    void setCollapsed(bool collapsed);
    void setClosable(bool closable);

signals:
    void activated();
    void closeRequested();
    // 鼠标悬停超过一小段延迟后触发——TabBar 借此弹出"标题+缩略图"预览
    // (tab 太多挤到看不清标题时用)。TabItem 自己不知道要显示什么内容，
    // 只负责"悬停够久了"这个时机判断；previewHideRequested() 在鼠标移出
    // 时发，不管预览有没有真的弹出过，调用方按"隐藏当前(如果有)"处理即可。
    void previewRequested();
    void previewHideRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    QSize sizeHint() const override;

private:
    QRect closeIconRect() const;

    Kind m_kind;
    QString m_protocolCode;
    QString m_osId;
    QString m_title;
    QString m_statusText;
    bool m_active = false;
    bool m_connected = false;
    bool m_closable = true;
    bool m_hovered = false;
    QTimer *m_previewTimer = nullptr;
};
