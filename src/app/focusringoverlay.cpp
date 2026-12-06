#include "app/focusringoverlay.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QPainter>

#include "style/theme.h"

FocusRingOverlay::FocusRingOverlay() : QWidget(nullptr)
{
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);
}

void FocusRingOverlay::attachTo(QWidget *target)
{
    if (target == nullptr || target->window() == nullptr) {
        detach();
        return;
    }
    // 目标控件被删时把环收掉，别留一个浮在空中的框（也避免 paintEvent 里
    // 的 m_target 变成悬空指针）。
    if (m_target != target) {
        if (m_targetDestroyed)
            QObject::disconnect(m_targetDestroyed);
        m_targetDestroyed = connect(target, &QObject::destroyed, this, &FocusRingOverlay::detach);
    }
    QWidget *host = target->window();
    if (parentWidget() != host)
        setParent(host);
    m_target = target;
    const QPoint topLeft = target->mapTo(host, QPoint(0, 0));
    setGeometry(QRect(topLeft, target->size()));
    raise();
    show();
}

void FocusRingOverlay::detach()
{
    if (m_targetDestroyed) {
        QObject::disconnect(m_targetDestroyed);
        m_targetDestroyed = {};
    }
    m_target = nullptr;
    hide();
}

void FocusRingOverlay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // 主按钮本身是 accent 底色，再用 accent 画环就看不见了——主按钮上用白环。
    const bool primary = m_target && m_target->property("variant").toString() == QLatin1String("primary");
    painter.setPen(QPen(primary ? QColor(255, 255, 255) : theme::accent(), 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect().adjusted(1, 1, -2, -2));
}

FocusRingController::FocusRingController(QObject *parent)
    : QObject(parent), m_overlay(new FocusRingOverlay)
{
    qApp->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *) { refresh(); });
}

FocusRingController::~FocusRingController()
{
    // overlay 挂到焦点控件所在的窗口下，窗口析构时可能已经把它删了；
    // QPointer 负责把悬空指针置空，这里只处理还活着的情况。
    if (m_overlay)
        delete m_overlay.data();
}

bool FocusRingController::eventFilter(QObject *watched, QEvent *event)
{
    // overlay 可能被它挂着的窗口一起删掉（QPointer 会置空）。这里所有分支都
    // 不能再假设它还在。
    if (!m_overlay)
        return QObject::eventFilter(watched, event);

    if (event->type() == QEvent::KeyPress) {
        m_keyboard = true;
        refresh();
    } else if (event->type() == QEvent::MouseButtonPress) {
        m_keyboard = false;
        m_overlay->detach();
    } else if ((event->type() == QEvent::Resize || event->type() == QEvent::Move
                || event->type() == QEvent::Show)
               && m_overlay->isVisible() && watched == m_overlay->parentWidget()) {
        refresh();
    }
    return QObject::eventFilter(watched, event);
}

void FocusRingController::refresh()
{
    if (!m_overlay)
        return;
    QWidget *widget = QApplication::focusWidget();
    // 列表/表格本身用选中行表达焦点，再套一圈大边框反而乱。
    if (!m_keyboard || widget == nullptr || !widget->isVisible() || !widget->isEnabled()
        || widget->inherits("QAbstractItemView")) {
        m_overlay->detach();
        return;
    }
    // **不要往临时弹窗里挂。** overlay 是目标控件所在窗口的子控件，弹窗关闭
    // 时它跟着被销毁；而"焦点切回主窗口"的 focusChanged 可能正好发生在弹窗
    // 析构过程中，attachTo() 会踩到正在销毁的窗口——实测关闭命令面板必崩
    // （FocusRingOverlay::attachTo 段错误）。主窗口上的焦点环照常工作，弹窗
    // 里的键盘焦点本来也一眼看得出来。
    QWidget *window = widget->window();
    if (window == nullptr || qobject_cast<QDialog *>(window) != nullptr) {
        m_overlay->detach();
        return;
    }
    m_overlay->attachTo(widget);
}
