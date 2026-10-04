#include "app/framelessdialog.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include "app/blueprintframe.h"
#include "style/theme.h"

namespace
{
// 标题栏本身负责拖动窗口——手法照抄 app/topbar.cpp 的 TopBar
// (startSystemMove() 优先，拿不到 windowHandle() 时退回手动追踪)，不重新
// 发明一遍；不需要信号，直接在这里把关闭按钮点击接到 dialog->reject()。
class DialogHeaderBar : public QWidget
{
public:
    explicit DialogHeaderBar(QWidget *parent) : QWidget(parent) { setObjectName(QStringLiteral("DialogHeader")); }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            QWindow *win = window()->windowHandle();
            if (win != nullptr && win->startSystemMove()) {
                event->accept();
                return;
            }
            m_dragging = true;
            m_dragStartGlobalPos = event->globalPosition().toPoint();
            m_dragStartWindowPos = window()->pos();
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging && (event->buttons() & Qt::LeftButton)) {
            const QPoint delta = event->globalPosition().toPoint() - m_dragStartGlobalPos;
            window()->move(m_dragStartWindowPos + delta);
            event->accept();
            return;
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            m_dragging = false;
        QWidget::mouseReleaseEvent(event);
    }

private:
    bool m_dragging = false;
    QPoint m_dragStartGlobalPos;
    QPoint m_dragStartWindowPos;
};
} // namespace

FramelessDialog::FramelessDialog(QWidget *parent) : QDialog(parent)
{
    setWindowFlag(Qt::FramelessWindowHint, true);
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto *outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(theme::kWindowShadowMargin, theme::kWindowShadowMargin,
                                     theme::kWindowShadowMargin, theme::kWindowShadowMargin);
    outerLayout->setSpacing(0);

    // 阴影由 FramelessDialog::paintEvent() 自己画在那圈透明边距里（不能用
    // QGraphicsDropShadowEffect，见 theme::paintWindowShadow 的注释）；
    // shell 只当"卡片子树"的容器，#DialogCard 的 QSS 边框也就不会被效果
    // 子树吃掉。
    auto *shell = new QWidget(this);
    outerLayout->addWidget(shell);

    auto *shellLayout = new QVBoxLayout(shell);
    shellLayout->setContentsMargins(0, 0, 0, 0);
    shellLayout->setSpacing(0);

    auto *card = new BlueprintFrame(shell);
    // 背景/边框颜色交给 assets/qss/tatoterm-{light,dark}.qss 的 #DialogCard
    // 规则，深浅色切换时随全局样式表重新加载，不在这里拼死；1px 发线边框
    // 由 BlueprintFrame::paintEvent() 画(为什么必须画在 card 这一层，见
    // app/blueprintframe.h)。
    card->setObjectName(QStringLiteral("DialogCard"));
    shellLayout->addWidget(card);

    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(0, 0, 0, 0);
    cardLayout->setSpacing(0);

    auto *header = new DialogHeaderBar(card);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace2(), 0);
    m_titleLabel = new QLabel(header);
    m_titleLabel->setFont(theme::headingFont(15));
    headerLayout->addWidget(m_titleLabel);
    headerLayout->addStretch(1);
    auto *closeButton = new QToolButton(header);
    closeButton->setText(QStringLiteral("✕"));
    closeButton->setObjectName(QStringLiteral("WindowButtonClose"));
    closeButton->setFixedSize(theme::kWindowButtonWidth, theme::kWindowButtonHeight);
    connect(closeButton, &QToolButton::clicked, this, &FramelessDialog::reject);
    headerLayout->addWidget(closeButton);
    cardLayout->addWidget(header);

    auto *body = new QWidget(card);
    m_bodyLayout = new QVBoxLayout(body);
    // 0 边距/0 间距是最中性的默认值——大多数子类会在这上面再搭一层自己的
    // 内边距(比如 ConnectionDialog 的 body/footer 各自管自己的 padding)；
    // 需要直接在这层加边距的子类(QuickConnectDialog 等)自己调
    // bodyLayout()->setContentsMargins(...)覆盖，跟以前"自己新建根布局时
    // 顺手设一遍"是同一个写法，只是布局对象换成了问基类要。
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(0);
    cardLayout->addWidget(body, 1);
}

void FramelessDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::WindowTitleChange)
        m_titleLabel->setText(windowTitle());
}

void FramelessDialog::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    theme::paintWindowShadow(painter,
                             rect().adjusted(theme::kWindowShadowMargin, theme::kWindowShadowMargin,
                                             -theme::kWindowShadowMargin, -theme::kWindowShadowMargin),
                             theme::kWindowShadowMargin);
}
