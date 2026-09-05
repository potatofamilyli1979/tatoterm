#include "mainwindow.h"

#include "fullscreenoverlay.h"
#include "sharedfolderdialog.h"
#include "spiceclient.h"
#include "spiceview.h"
#include "titlebar.h"
#include "usbredirectdialog.h"

#include <QApplication>
#include <QDateTime>
#include <QDebug>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

MainWindow::MainWindow(SpiceClient *client, QWidget *parent) : QWidget(parent), m_client(client)
{
    setWindowFlag(Qt::FramelessWindowHint, true);
    setAttribute(Qt::WA_StyledBackground, true);
    setMouseTracking(true);
    setStyleSheet(QStringLiteral("MainWindow { background: #141414; }"));
    resize(1024, 768);

    m_rootLayout = new QVBoxLayout(this);
    // 0 margins——之前这里留了 kResizeMargin 像素给 MainWindow 自己接收
    // 边缘缩放的按下事件,代价是窗口周围会有一圈肉眼可见的边框。现在边缘
    // 缩放改成用 eventFilter() 全局拦截(见 eventFilter() 的实现和
    // mainwindow.h 顶部注释),不再需要这圈裸露区域,标题栏/画面/状态栏
    // 可以铺满整个窗口,不留缝隙。
    m_rootLayout->setContentsMargins(0, 0, 0, 0);
    m_rootLayout->setSpacing(0);

    m_titleBar = new TitleBar(this);
    m_rootLayout->addWidget(m_titleBar);

    m_spiceView = new SpiceView(client, this);
    m_rootLayout->addWidget(m_spiceView, 1);

    m_statusRow = new QWidget(this);
    m_statusRow->setAttribute(Qt::WA_StyledBackground, true);
    m_statusRow->setStyleSheet(QStringLiteral("background: #1a1a1a;"));
    m_statusRow->setFixedHeight(24);
    // 跟 TitleBar 构造函数里 setCursor(Qt::ArrowCursor) 同一个道理——状态栏
    // 贴着窗口底边,鼠标从底边缩放热区移进状态栏时会有同样的光标继承问题,
    // 这里一并堵上。
    m_statusRow->setCursor(Qt::ArrowCursor);
    auto *statusLayout = new QHBoxLayout(m_statusRow);
    statusLayout->setContentsMargins(8, 2, 8, 2);
    m_statusLabel = new QLabel(QStringLiteral("未连接"), m_statusRow);
    m_statusLabel->setStyleSheet(QStringLiteral("color: #9a9a9a;"));
    m_videoStatusLabel = new QLabel(QStringLiteral("视频: 未启用"), m_statusRow);
    m_videoStatusLabel->setStyleSheet(QStringLiteral("color: #9a9a9a;"));
    statusLayout->addWidget(m_statusLabel);
    statusLayout->addStretch(1);
    statusLayout->addWidget(m_videoStatusLabel);
    m_rootLayout->addWidget(m_statusRow);

    // 全屏时才会用到的悬浮工具条——挂在 MainWindow 底下(不是挂在
    // SpiceView 底下),这样它的坐标系是整个窗口客户区,repositionInParent()
    // 按窗口宽度居中摆放的算法才对得上;平时(非全屏)一直是隐藏状态。
    m_overlay = new FullscreenOverlay(this);

    m_overlayHideTimer = new QTimer(this);
    m_overlayHideTimer->setSingleShot(true);
    connect(m_overlayHideTimer, &QTimer::timeout, this, [this]() {
        if (!m_overlayHovered) {
            m_overlay->hide();
        }
    });
    connect(m_overlay, &FullscreenOverlay::hoverStateChanged, this, [this](bool hovered) {
        m_overlayHovered = hovered;
        if (hovered) {
            m_overlayHideTimer->stop();
        } else {
            scheduleHideOverlayBar();
        }
    });

    // 标题栏 / 全屏悬浮条上的按钮都接到同一套处理逻辑上——两条工具条只是
    // "什么时候显示"不一样,点击之后要做的事完全一样。
    connect(m_titleBar, &TitleBar::sendKeyComboRequested, this, &MainWindow::handleKeyCombo);
    connect(m_overlay->toolbar(), &ActionToolbar::sendKeyComboRequested, this,
            &MainWindow::handleKeyCombo);
    connect(m_titleBar, &TitleBar::usbRedirectRequested, this, &MainWindow::showUsbRedirectDialog);
    connect(m_overlay->toolbar(), &ActionToolbar::usbRedirectRequested, this,
            &MainWindow::showUsbRedirectDialog);
    connect(m_titleBar, &TitleBar::sharedFolderRequested, this, &MainWindow::showSharedFolderDialog);
    connect(m_overlay->toolbar(), &ActionToolbar::sharedFolderRequested, this,
            &MainWindow::showSharedFolderDialog);
    connect(m_titleBar, &TitleBar::screenshotRequested, this, &MainWindow::takeScreenshot);
    connect(m_overlay->toolbar(), &ActionToolbar::screenshotRequested, this,
            &MainWindow::takeScreenshot);
    connect(m_titleBar, &TitleBar::relativeMouseModeRequested, this,
            &MainWindow::requestRelativeMouseMode);
    connect(m_overlay->toolbar(), &ActionToolbar::relativeMouseModeRequested, this,
            &MainWindow::requestRelativeMouseMode);
    connect(m_titleBar, &TitleBar::fullscreenToggleRequested, this,
            &MainWindow::toggleFullscreen);
    connect(m_overlay->toolbar(), &ActionToolbar::fullscreenToggleRequested, this,
            &MainWindow::toggleFullscreen);
    connect(m_titleBar, &TitleBar::minimizeRequested, this, &MainWindow::showMinimized);
    connect(m_titleBar, &TitleBar::maximizeRestoreRequested, this, [this]() {
        if (isMaximized()) {
            showNormal();
        } else {
            showMaximized();
        }
    });
    connect(m_titleBar, &TitleBar::closeRequested, this, &MainWindow::close);

    // Shift+F11:跟 virt-viewer 默认的全屏快捷键保持一致(没有用裸 F11 或
    // Escape——这两个在很多场景下用户会希望能发给虚拟机里的应用,不该被
    // 客户端自己拦掉)。
    auto *fullscreenShortcut = new QShortcut(QKeySequence(Qt::SHIFT + Qt::Key_F11), this);
    connect(fullscreenShortcut, &QShortcut::activated, this, &MainWindow::toggleFullscreen);

    // 全屏状态下,SpiceView 会铺满整个窗口,"鼠标是否靠近屏幕顶端"这件事
    // 已经不是某一个子 widget 自己能判断的范围了,只能装一个全局事件过滤器
    // 用鼠标的全局坐标去跟这个窗口自己的几何范围比——具体原因见
    // fullscreenoverlay.h 顶部注释。
    qApp->installEventFilter(this);
}

void MainWindow::setWindowTitleText(const QString &text)
{
    setWindowTitle(text);
    m_titleBar->setTitleText(text);
}

void MainWindow::toggleFullscreen()
{
    const bool enteringFullscreen = !isFullScreen();
    if (enteringFullscreen) {
        m_wasMaximizedBeforeFullscreen = isMaximized();
        m_titleBar->hide();
        m_statusRow->hide();
        // 注意:这里以前还会调用 m_rootLayout->setContentsMargins(...)
        // (进全屏清零、退出全屏恢复成 kResizeMargin 四边)——这是去掉窗口
        // 可见边框那次重构(见 mainwindow.h 顶部注释)遗留下来、没跟着改掉
        // 的第二条 margin 设置路径,构造函数里已经把 margins 永久设成 0 了
        // (边缘缩放的命中检测现在完全靠 eventFilter() 全局拦截,不再依赖
        // margin 留出的裸露区域),这里如果继续在退出全屏时把 margins 改回
        // kResizeMargin,就会导致"全屏一次再还原,窗口又出现那圈边框"—— 一个
        // 真实复现过的问题。所以全屏切换现在完全不碰 margins,构造函数设的
        // 0 从此不再变。
        showFullScreen();
    } else {
        showNormal();
        if (m_wasMaximizedBeforeFullscreen) {
            showMaximized();
        }
        m_titleBar->show();
        m_statusRow->show();
        m_overlay->hide();
    }
    m_titleBar->setFullscreenState(enteringFullscreen);
    m_overlay->toolbar()->setFullscreenState(enteringFullscreen);
}

void MainWindow::handleKeyCombo(ActionToolbar::KeyCombo combo)
{
    if (!m_client) {
        return;
    }
    // AT Set-1(XT)扫描码基础表——非扩展键直接是这个值;扩展键(原来带
    // 0xE0 前缀的)按 spice_inputs_channel_key_press() 自己文档的规则改成
    // "去掉前缀、跟 0x100 或运算"。这几个组合键里只有 Delete 和左 Win 键
    // 是扩展键,别的都是基础区。
    constexpr quint32 kLCtrl = 0x1D;
    constexpr quint32 kLAlt = 0x38;
    constexpr quint32 kLShift = 0x2A;
    constexpr quint32 kEsc = 0x01;
    constexpr quint32 kTab = 0x0F;
    constexpr quint32 kF4 = 0x3E;
    constexpr quint32 kDelete = 0x53 | 0x100;
    constexpr quint32 kLWin = 0x5B | 0x100;

    switch (combo) {
    case ActionToolbar::KeyCombo::CtrlAltDelete:
        m_client->sendKeySequence({kLCtrl, kLAlt, kDelete});
        break;
    case ActionToolbar::KeyCombo::CtrlShiftEsc:
        m_client->sendKeySequence({kLCtrl, kLShift, kEsc});
        break;
    case ActionToolbar::KeyCombo::AltTab:
        m_client->sendKeySequence({kLAlt, kTab});
        break;
    case ActionToolbar::KeyCombo::AltF4:
        m_client->sendKeySequence({kLAlt, kF4});
        break;
    case ActionToolbar::KeyCombo::WinKey:
        m_client->sendKeySequence({kLWin});
        break;
    }
}

void MainWindow::showUsbRedirectDialog()
{
    if (m_client == nullptr) {
        return;
    }
    // 单例:同一个 MainWindow 只开一份 USB 对话框——重复点按钮的话把已经
    // 开着的那份带到前台,而不是叠一堆功能一样的窗口。用 QPointer 存
    // (不是普通指针)是因为用户直接点了对话框的关闭按钮/× 之后,Qt 会
    // 自动 deleteLater() 这个 QDialog(下面 new 的时候没传
    // Qt::WA_DeleteOnClose 也没关系,QDialog::accept()/reject() 默认行为
    // 本来就会隐藏而非销毁——这里显式设了 WA_DeleteOnClose,所以确实需要
    // QPointer 才能正确感知"已经被销毁,该新建一个了")。
    if (m_usbDialog.isNull()) {
        m_usbDialog = new UsbRedirectDialog(m_client, this);
        m_usbDialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_usbDialog->show();
    m_usbDialog->raise();
    m_usbDialog->activateWindow();
}

void MainWindow::showSharedFolderDialog()
{
    if (m_client == nullptr) {
        return;
    }
    if (m_sharedFolderDialog.isNull()) {
        m_sharedFolderDialog = new SharedFolderDialog(m_client, this);
        m_sharedFolderDialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_sharedFolderDialog->show();
    m_sharedFolderDialog->raise();
    m_sharedFolderDialog->activateWindow();
}

void MainWindow::takeScreenshot()
{
    if (m_spiceView == nullptr) {
        return;
    }
    // currentFrame() 拿的是 VideoClient 解码出来、还没叠加本地鼠标指针的
    // 那一份——截图只要虚拟机画面本身,详见 spiceview.h 里的注释。
    const QImage frame = m_spiceView->currentFrame();
    if (frame.isNull()) {
        QMessageBox::information(this, QStringLiteral("截屏"),
                                  QStringLiteral("还没收到任何画面,暂时无法截屏。"));
        return;
    }

    // 默认存到系统"图片"目录,取不到的话(比如某些精简 Linux 桌面环境
    // 没配置这个 XDG 目录)退回用户主目录,不能让 QFileDialog 的默认路径
    // 直接是空字符串(会表现成打开在一个不确定的当前工作目录)。
    QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (defaultDir.isEmpty()) {
        defaultDir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    }
    const QString defaultName =
        QStringLiteral("cloudpc-%1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-hhmmss")));
    const QString defaultPath = defaultDir.isEmpty() ? defaultName : defaultDir + QLatin1Char('/') + defaultName;

    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存截屏"), defaultPath,
        QStringLiteral("PNG 图片 (*.png);;JPEG 图片 (*.jpg *.jpeg);;所有文件 (*)"));
    if (path.isEmpty()) {
        return; // 用户取消了保存对话框
    }

    // QImage::save() 靠文件扩展名猜格式;用户在保存对话框里如果手动改了
    // 文件名、去掉了/换了扩展名,这里给个兜底,统一按 PNG 存(截屏这种场景
    // 无损优先,PNG 是最合理的默认选择)。
    bool ok = false;
    if (path.endsWith(QStringLiteral(".jpg"), Qt::CaseInsensitive) ||
        path.endsWith(QStringLiteral(".jpeg"), Qt::CaseInsensitive)) {
        ok = frame.save(path, "JPG");
    } else if (path.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
        ok = frame.save(path, "PNG");
    } else {
        ok = frame.save(path + QStringLiteral(".png"), "PNG");
    }

    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("截屏"),
                              QStringLiteral("保存失败,请检查路径是否有写入权限。"));
    }
}

void MainWindow::requestRelativeMouseMode()
{
    if (m_client == nullptr) {
        return;
    }
    // 只负责发请求——真正切换要等服务端确认(见
    // SpiceClient::mouseModeChanged 信号接到 SpiceView::setRelativeMouseMode
    // 那条连接,在 main.cpp 里),这里不直接操作 SpiceView,虚拟机侧要是不
    // 支持相对模式(理论上不太可能,任何虚拟机都该支持传统 PS/2 风格的
    // server 模式,但不排除某些精简配置真的没有),点了按钮也不会有任何
    // 本地状态变化,不会把 UI 卡在一个假的"已切换"状态里。
    m_client->requestMouseMode(true);
}

void MainWindow::showOverlayBar()
{
    m_overlayHideTimer->stop();
    if (!m_overlay->isVisible()) {
        m_overlay->repositionInParent();
        m_overlay->show();
    }
}

void MainWindow::scheduleHideOverlayBar()
{
    if (!m_overlayHovered) {
        m_overlayHideTimer->start(600);
    }
}

Qt::Edges MainWindow::edgeAt(const QPoint &pos) const
{
    Qt::Edges edges;
    if (pos.x() <= kResizeMargin) {
        edges |= Qt::LeftEdge;
    } else if (pos.x() >= width() - kResizeMargin) {
        edges |= Qt::RightEdge;
    }
    // 顶边用更窄的 kTopResizeMargin(不是 kResizeMargin)——见 mainwindow.h
    // 里这个常量的注释,顶边这圈感应带跟标题栏的按钮区域是重叠的。
    if (pos.y() <= kTopResizeMargin) {
        edges |= Qt::TopEdge;
    } else if (pos.y() >= height() - kResizeMargin) {
        edges |= Qt::BottomEdge;
    }
    return edges;
}

void MainWindow::mousePressEvent(QMouseEvent *event)
{
    // 边缘缩放的检测已经挪到 eventFilter() 里全局拦截(见那里的详细
    // 注释)——0 margins 之后标题栏/画面/状态栏铺满了整个窗口,MainWindow
    // 自己基本不会再直接收到鼠标事件,这几个 protected override 留着只是
    // 兜底(万一某天布局变化、又出现了没被子 widget 占用的裸露区域),
    // 不再包含任何缩放逻辑,避免跟 eventFilter() 里的逻辑重复/冲突。
    QWidget::mousePressEvent(event);
}

void MainWindow::mouseMoveEvent(QMouseEvent *event)
{
    QWidget::mouseMoveEvent(event);
}

void MainWindow::mouseReleaseEvent(QMouseEvent *event)
{
    QWidget::mouseReleaseEvent(event);
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::WindowStateChange) {
        m_titleBar->setMaximizedState(isMaximized());
    } else if (event->type() == QEvent::ActivationChange) {
        // 窗口失去激活状态(切到别的应用/被弹窗抢焦点之类)——如果这时候
        // SpiceView 还记着"有鼠标按键处于按下状态",大概率是对应的
        // mouseReleaseEvent 因为焦点被打断而没能送到,不主动纠正的话虚拟机
        // 那边会一直以为这个按键仍按着,后续操作会跟这个"幽灵按下"叠加。
        // 这是防御性的兜底,不是本次问题已确认的根因——具体见 SpiceView::
        // forceReleaseHeldButtons() 的注释。
        if (!isActiveWindow() && m_spiceView != nullptr) {
            m_spiceView->forceReleaseHeldButtons();
        }
    }
    QWidget::changeEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_overlay->isVisible()) {
        m_overlay->repositionInParent();
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // 只在全屏状态下、鼠标移动事件才需要处理——非全屏时标题栏本来就一直
    // 显示,不需要这套"靠近顶端才出现"的逻辑。用全局过滤器是因为全屏时
    // SpiceView 铺满整个窗口,鼠标移动事件会被它(而不是 MainWindow 自己)
    // 收到,普通的 mouseMoveEvent 覆盖不到这个场景。
    if (isFullScreen() && event->type() == QEvent::MouseMove) {
        auto *mouseEvent = static_cast<QMouseEvent *>(event);
        const QPoint localPos = mapFromGlobal(mouseEvent->globalPos());
        const bool nearTop =
            localPos.y() >= 0 && localPos.y() <= kTopHotZone && localPos.x() >= 0 && localPos.x() < width();
        if (nearTop) {
            showOverlayBar();
        } else if (!m_overlayHovered && m_overlay->isVisible() &&
                   localPos.y() > m_overlay->geometry().bottom() + 20) {
            scheduleHideOverlayBar();
        }
    }

    // ---- 边缘缩放:全局拦截 ----
    // 见 mainwindow.h 顶部注释和 kResizeMargin 那几个常量的说明——0 margins
    // 之后标题栏/画面/状态栏铺满了整个窗口,MainWindow 自己不会再直接收到
    // 边缘区域的鼠标事件,必须在事件真正送到具体是哪个子 widget 之前,在
    // 这个全局过滤器里先判断"这次按下/移动/松开是不是发生在窗口边缘
    // kResizeMargin 像素以内",是的话在这里处理掉并返回 true 吞掉这次
    // 事件(不再转发给子 widget,不然子 widget 会把这次按下当成自己的
    // 正常点击/拖拽来处理);不是的话什么都不做、正常放行。
    //
    // 只在非全屏、非最大化状态下生效——这两种状态下窗口本来就没有"边缘"
    // 这个概念(要么铺满整个屏幕,要么由窗口管理器接管了大小)。
    if (!isFullScreen() && !isMaximized()) {
        auto *w = qobject_cast<QWidget *>(watched);
        // 只处理属于这个顶层窗口自己的子 widget 上发生的事件——避免误吞
        // 别的顶层窗口(比如 showUsbRedirectDialog() 弹出的 USB 设备列表)
        // 上的点击。
        if (w != nullptr && w->window() == this) {
            if (event->type() == QEvent::MouseButtonPress && m_resizeEdges == Qt::Edges()) {
                auto *mouseEvent = static_cast<QMouseEvent *>(event);
                if (mouseEvent->button() == Qt::LeftButton) {
                    const QPoint localPos = mapFromGlobal(mouseEvent->globalPos());
                    const Qt::Edges edges = edgeAt(localPos);
                    if (edges != Qt::Edges()) {
                        // 这里不再尝试 startSystemResize()——已经改回来过
                        // 一次又改回去了,记录一下原因,别再反复横跳:
                        // startSystemMove() 换回来之后,已经用真实拖拽日志
                        // 证实移动是真的生效了;但缩放换成
                        // startSystemResize() 之后用户反馈"边缘不能缩放了"
                        // ——最可能的解释是它跟 move() 当初的表现不一样:
                        // move() 是"Qt 自己以为成功了,但请求根本没传达给
                        // 窗口系统";startSystemResize() 更可能是"请求确实
                        // 传达了,但这个合成器对 resize 这个 xdg_toplevel
                        // 请求的支持不完整,返回 true 却什么都没做"——不管
                        // 是哪种,结果都一样:我们相信了它的 true 返回值,
                        // 直接 return 掉了,再也没机会走到下面手动改
                        // setGeometry() 这条路径,而这条路径是之前已经
                        // 用真实窗口大小变化确认过确实有效的(用户当时反馈
                        // "窗口确实变化了,视频画面被拉伸了")。缩放不像
                        // 移动那样"除了系统级 API 没有能用的备选方案",
                        // 已经有一条确认可靠的手动路径,没必要再赌
                        // startSystemResize() 这个不确定是否真的被这个
                        // 合成器完整支持的 API,直接用手动的。
                        m_resizeEdges = edges;
                        m_resizeStartGeometry = geometry();
                        m_resizeStartGlobalPos = mouseEvent->globalPos();
                        qDebug() << "[mainwindow] mousePress(手动缩放) edges=" << edges
                                 << "windowSize=" << size();
                        return true;
                    }
                }
            } else if (event->type() == QEvent::MouseMove && m_resizeEdges != Qt::Edges()) {
                auto *mouseEvent = static_cast<QMouseEvent *>(event);
                if (!(mouseEvent->buttons() & Qt::LeftButton)) {
                    // 按键已经松开了但我们没能收到匹配的 release(这个
                    // 会话里反复出现过的同一类问题的又一个变种)——直接在
                    // 这里顺手收尾,不要让 m_resizeEdges 卡死在非空状态。
                    m_resizeEdges = Qt::Edges();
                } else {
                    const QPoint delta = mouseEvent->globalPos() - m_resizeStartGlobalPos;
                    QRect g = m_resizeStartGeometry;
                    const int minW = qMax(minimumWidth(), 200);
                    const int minH = qMax(minimumHeight(), 150);
                    if (m_resizeEdges.testFlag(Qt::LeftEdge)) {
                        g.setLeft(qMin(g.left() + delta.x(), g.right() - minW));
                    }
                    if (m_resizeEdges.testFlag(Qt::RightEdge)) {
                        g.setRight(qMax(g.right() + delta.x(), g.left() + minW));
                    }
                    if (m_resizeEdges.testFlag(Qt::TopEdge)) {
                        g.setTop(qMin(g.top() + delta.y(), g.bottom() - minH));
                    }
                    if (m_resizeEdges.testFlag(Qt::BottomEdge)) {
                        g.setBottom(qMax(g.bottom() + delta.y(), g.top() + minH));
                    }
                    setGeometry(g);
                    return true;
                }
            } else if (event->type() == QEvent::MouseButtonRelease && m_resizeEdges != Qt::Edges()) {
                auto *mouseEvent = static_cast<QMouseEvent *>(event);
                if (mouseEvent->button() == Qt::LeftButton) {
                    qDebug() << "[mainwindow] resize ended(手动兜底路径), finalGeometry=" << geometry();
                    m_resizeEdges = Qt::Edges();
                    if (m_client) {
                        // 缩放刚结束——不等 SpiceClient::updateDisplayResolution()
                        // 内部那个"每次拖拽中的尺寸变化都会被打断重置"的
                        // 1 秒防抖,直接主动把最终分辨率立即发出去。
                        m_client->flushDisplayResolution();
                    }
                    return true;
                }
            }
        }
    }

    return QWidget::eventFilter(watched, event);
}
