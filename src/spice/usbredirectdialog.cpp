#include "spice/usbredirectdialog.h"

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

namespace
{
quintptr itemHandle(const QListWidgetItem *item)
{
    return static_cast<quintptr>(item->data(Qt::UserRole).toULongLong());
}
} // namespace

UsbRedirectDialog::UsbRedirectDialog(SpiceClient *client, QWidget *parent) : QDialog(parent), m_client(client)
{
    setWindowTitle(QStringLiteral("USB 设备重定向"));
    resize(420, 360);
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
        "  padding: 4px 14px;"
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
    // 不在这里立刻刷新——连接/断开都是异步的，真正的状态变化会通过
    // usbDeviceListChanged() 信号回来的时候再刷新。
}

void UsbRedirectDialog::handleUsbError(const QString &description, const QString &message)
{
    QMessageBox::warning(this, QStringLiteral("USB 重定向失败"),
                          QStringLiteral("%1: %2").arg(description, message));
}
