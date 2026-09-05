#include "usbredirectdialog.h"

#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace {
// handle(quintptr)存到 QListWidgetItem 的 UserRole 数据里——quintptr 在
// 这个 PoC 支持的平台上跟 qulonglong 位宽一致(都是 64 位),用 qulonglong
// 承载可以直接被 QVariant 原生支持,不需要额外 Q_DECLARE_METATYPE。
quintptr itemHandle(const QListWidgetItem *item)
{
    return static_cast<quintptr>(item->data(Qt::UserRole).toULongLong());
}
} // namespace

UsbRedirectDialog::UsbRedirectDialog(SpiceClient *client, QWidget *parent)
    : QDialog(parent), m_client(client)
{
    setWindowTitle(QStringLiteral("USB 设备重定向"));
    resize(420, 360);
    // 背景透明/按钮不渲染那个问题的一部分:先显式给个不透明背景色,排除
    // "这个顶层窗口真的是透明的"这一种可能——跟 mainwindow.cpp 里
    // MainWindow 自己给自己设背景色是同一个道理(Qt 在有些窗口环境下不能
    // 依赖“默认就是不透明”这个假设)。另一半修复见 showEvent()。
    //
    // 第一版只在 `UsbRedirectDialog { ... }` 这一条规则里带了个
    // `color:`,结果背景改深了、文字颜色却没跟着变——QSS 的 `color`
    // 属性只管这个选择器自己画的文字,不会顺着子 widget 一路继承下去
    // (尤其是 QListWidget 的条目文字,取的是它自己的 QPalette,压根不受
    // 父级 QSS 的 `color` 影响),而系统主题本身给的默认文字颜色如果也偏深,
    // 就会出现"背景是深的、文字也是深的,整个看不见"这种情况。这里改成
    // 对每个具体子 widget 类型都显式写一条颜色规则,不依赖任何继承/主题
    // 默认值。
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral(
        "UsbRedirectDialog { background: #262626; }"
        "UsbRedirectDialog QLabel { color: #e8e8e8; background: transparent; }"
        "UsbRedirectDialog QListWidget {"
        "  color: #e8e8e8; background: #1c1c1c; border: 1px solid #3a3a3a;"
        "}"
        "UsbRedirectDialog QListWidget::item:selected { background: #3a5a8a; color: #ffffff; }"
        "UsbRedirectDialog QPushButton {"
        "  color: #e8e8e8; background: #3a3a3a; border: 1px solid #4a4a4a;"
        "  padding: 4px 14px; border-radius: 3px;"
        "}"
        "UsbRedirectDialog QPushButton:hover { background: #454545; }"
        "UsbRedirectDialog QPushButton:disabled { color: #888888; background: #2e2e2e; }"));

    auto *layout = new QVBoxLayout(this);

    m_hintLabel = new QLabel(this);
    m_hintLabel->setWordWrap(true);
    layout->addWidget(m_hintLabel);

    m_listWidget = new QListWidget(this);
    connect(m_listWidget, &QListWidget::itemSelectionChanged, this,
            &UsbRedirectDialog::handleSelectionChanged);
    connect(m_listWidget, &QListWidget::itemDoubleClicked, this,
            &UsbRedirectDialog::handleConnectToggle);
    layout->addWidget(m_listWidget, 1);

    auto *buttonRow = new QHBoxLayout();
    auto *refreshButton = new QPushButton(QStringLiteral("刷新"), this);
    connect(refreshButton, &QPushButton::clicked, this, &UsbRedirectDialog::refreshList);
    buttonRow->addWidget(refreshButton);
    buttonRow->addStretch(1);

    m_toggleButton = new QPushButton(QStringLiteral("连接"), this);
    m_toggleButton->setEnabled(false);
    connect(m_toggleButton, &QPushButton::clicked, this, &UsbRedirectDialog::handleConnectToggle);
    buttonRow->addWidget(m_toggleButton);

    auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonRow->addWidget(closeButton);

    layout->addLayout(buttonRow);

    if (m_client != nullptr) {
        connect(m_client, &SpiceClient::usbDeviceListChanged, this, &UsbRedirectDialog::refreshList);
        connect(m_client, &SpiceClient::usbDeviceError, this, &UsbRedirectDialog::handleUsbError);
    }

    refreshList();
}

void UsbRedirectDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    // 排查"对话框背景透明、按钮要鼠标移上去(触发重绘)才显示出来"这个
    // 问题:结合之前排查窗口拖拽/缩放时已经确认过的情况——这个环境下的
    // 合成器对刚映射(map)出来的顶层窗口表面处理不完全符合预期(参见
    // mainwindow.h 顶部关于 startSystemMove()/startSystemResize() 的
    // 注释,是同一类"协议/合成器行为不完全标准"的环境限制,不是这段代码
    // 逻辑本身的 bug)——现象是窗口的第一帧没有被合成器正确取到/显示,
    // 要等下一次真正的重绘请求(比如鼠标移动经过按钮触发 hover 重绘)才会
    // 显示出正确内容。这里不指望用户凑巧去移动鼠标,主动在 show() 之后
    // 补发两次强制重绘请求:一次在下一轮事件循环(0ms,这时候窗口大概率
    // 已经真正 map 出来了,比在 showEvent() 里同步调 repaint() 更可靠),
    // 一次再晚一点(80ms,给合成器多一点缓冲时间,双重保险)。
    QTimer::singleShot(0, this, [this]() { repaint(); });
    QTimer::singleShot(80, this, [this]() { repaint(); });
}

void UsbRedirectDialog::refreshList()
{
    if (m_client == nullptr || !m_client->isUsbRedirectionAvailable()) {
        m_hintLabel->setText(
            QStringLiteral("当前连接不支持 USB 重定向(未连接,或者这份客户端没有编译 usbredir 支持)。"));
        m_listWidget->clear();
        m_toggleButton->setEnabled(false);
        return;
    }

    // 记住当前选中的是哪个 handle,重建列表之后尽量恢复选中(不然每次
    // 插拔任意一个设备,用户刚选好的那一项就被清掉了,体验很差)。
    const quintptr previouslySelected =
        m_listWidget->currentItem() != nullptr ? itemHandle(m_listWidget->currentItem()) : 0;

    m_listWidget->clear();

    const QVector<SpiceClient::UsbDeviceInfo> devices = m_client->listUsbDevices();
    if (devices.isEmpty()) {
        m_hintLabel->setText(QStringLiteral("没有检测到可重定向的 USB 设备(键盘/鼠标等已经被系统"
                                             "占用的输入设备通常不会出现在这里)。"));
    } else {
        m_hintLabel->setText(QStringLiteral("双击设备,或选中后点下面的按钮,把它重定向给云电脑。"));
    }

    for (const SpiceClient::UsbDeviceInfo &info : devices) {
        const QString statusText = info.isConnected
            ? QStringLiteral("[已连接] ")
            : (info.canRedirect ? QString() : QStringLiteral("[暂不可用] "));
        auto *item = new QListWidgetItem(statusText + info.description, m_listWidget);
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(static_cast<qulonglong>(info.handle)));
        if (!info.canRedirect && !info.isConnected) {
            // 通常是虚拟机侧空闲的 usbredir 通道已经用完了——仍然显示出来
            // (让用户知道这个设备存在),但禁用掉,点了也没用。
            item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
        }
        if (info.handle == previouslySelected) {
            item->setSelected(true);
            m_listWidget->setCurrentItem(item);
        }
    }

    handleSelectionChanged();
}

void UsbRedirectDialog::handleSelectionChanged()
{
    QListWidgetItem *item = m_listWidget->currentItem();
    if (item == nullptr) {
        m_toggleButton->setEnabled(false);
        m_toggleButton->setText(QStringLiteral("连接"));
        return;
    }
    // 用列表项文字里有没有 "[已连接]" 前缀来判断当前状态,不用另外再存一份
    // isConnected——这个对话框规模很小,没必要为了省一次字符串比较专门加
    // 一个 QHash<quintptr, bool> 缓存。
    const bool isConnected = item->text().startsWith(QStringLiteral("[已连接]"));
    m_toggleButton->setText(isConnected ? QStringLiteral("断开") : QStringLiteral("连接"));
    m_toggleButton->setEnabled(item->flags() & Qt::ItemIsEnabled);
}

void UsbRedirectDialog::handleConnectToggle()
{
    if (m_client == nullptr) {
        return;
    }
    QListWidgetItem *item = m_listWidget->currentItem();
    if (item == nullptr) {
        return;
    }
    const quintptr handle = itemHandle(item);
    const bool isConnected = item->text().startsWith(QStringLiteral("[已连接]"));
    if (isConnected) {
        m_client->disconnectUsbDevice(handle);
    } else {
        m_client->connectUsbDevice(handle);
    }
    // 不在这里立刻刷新列表——连接/断开都是异步的(GAsyncReadyCallback),
    // 真正的状态变化会通过 usbDeviceListChanged() 信号回来的时候再刷新,
    // 这里刷新的话看到的还是操作之前的旧状态,容易让人误以为点了没反应。
}

void UsbRedirectDialog::handleUsbError(const QString &description, const QString &message)
{
    QMessageBox::warning(this, QStringLiteral("USB 重定向失败"),
                          QStringLiteral("%1: %2").arg(description, message));
}
