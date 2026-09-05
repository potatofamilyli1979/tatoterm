#include "spice/sharedfolderdialog.h"

#include "spice/spiceclient.h"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

SharedFolderDialog::SharedFolderDialog(SpiceClient *client, QWidget *parent) : QDialog(parent), m_client(client)
{
    setWindowTitle(QStringLiteral("本地目录映射"));
    resize(440, 240);
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral(
        "SharedFolderDialog { background: #262626; }"
        "SharedFolderDialog QLabel { color: #e8e8e8; background: transparent; }"
        "SharedFolderDialog QCheckBox { color: #e8e8e8; background: transparent; }"
        "SharedFolderDialog QLineEdit {"
        "  color: #e8e8e8; background: #1c1c1c; border: 1px solid #3a3a3a; padding: 2px 6px;"
        "}"
        "SharedFolderDialog QPushButton {"
        "  color: #e8e8e8; background: #3a3a3a; border: 1px solid #4a4a4a;"
        "  padding: 4px 14px;"
        "}"
        "SharedFolderDialog QPushButton:hover { background: #454545; }"));

    auto *layout = new QVBoxLayout(this);

    auto *hintLabel = new QLabel(
        QStringLiteral("选一个本地目录映射给云电脑——虚拟机那边要装了对应的 agent"
                        "(Windows 是 spice-webdavd,Linux 客户机一般靠 gvfs 的 dav 后端)"
                        "才能看到,具体挂载点/盘符由虚拟机系统自己决定。\n\n"
                        "改了共享目录之后,虚拟机那边已经挂载好的网络驱动器不一定会自动刷新出"
                        "新内容——先试试在虚拟机里断开再重新连接一下这个驱动器/挂载点。"),
        this);
    hintLabel->setWordWrap(true);
    layout->addWidget(hintLabel);

    auto *pathRow = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setReadOnly(true);
    m_pathEdit->setPlaceholderText(QStringLiteral("尚未选择目录"));
    pathRow->addWidget(m_pathEdit, 1);
    auto *browseButton = new QPushButton(QStringLiteral("浏览..."), this);
    connect(browseButton, &QPushButton::clicked, this, &SharedFolderDialog::browseForFolder);
    pathRow->addWidget(browseButton);
    layout->addLayout(pathRow);

    m_readOnlyCheckBox = new QCheckBox(QStringLiteral("只读(推荐——避免虚拟机直接改宿主机文件)"), this);
    m_readOnlyCheckBox->setChecked(true);
    layout->addWidget(m_readOnlyCheckBox);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    layout->addStretch(1);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->addStretch(1);

    m_stopButton = new QPushButton(QStringLiteral("停止共享"), this);
    connect(m_stopButton, &QPushButton::clicked, this, &SharedFolderDialog::stopSharing);
    buttonRow->addWidget(m_stopButton);

    auto *applyButton = new QPushButton(QStringLiteral("开始共享"), this);
    connect(applyButton, &QPushButton::clicked, this, &SharedFolderDialog::applyShare);
    buttonRow->addWidget(applyButton);

    auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttonRow->addWidget(closeButton);

    layout->addLayout(buttonRow);

    if (m_client != nullptr) {
        connect(m_client, &SpiceClient::webdavChannelReady, this,
                &SharedFolderDialog::handleWebdavChannelReady);
        m_pathEdit->setText(m_client->sharedDirectory());
        m_readOnlyCheckBox->setChecked(m_client->isSharedDirectoryReadOnly());
    }

    refreshStatus();
}

void SharedFolderDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    QTimer::singleShot(0, this, [this]() { repaint(); });
    QTimer::singleShot(80, this, [this]() { repaint(); });
}

void SharedFolderDialog::browseForFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择要映射的目录"),
        m_pathEdit->text().isEmpty() ? QDir::homePath() : m_pathEdit->text());
    if (!dir.isEmpty()) {
        m_pathEdit->setText(dir);
    }
}

void SharedFolderDialog::applyShare()
{
    if (m_client == nullptr) {
        return;
    }
    if (m_pathEdit->text().isEmpty()) {
        m_statusLabel->setText(QStringLiteral("请先选一个目录。"));
        return;
    }
    m_client->setSharedDirectory(m_pathEdit->text(), m_readOnlyCheckBox->isChecked());
    refreshStatus();
}

void SharedFolderDialog::stopSharing()
{
    if (m_client == nullptr) {
        return;
    }
    m_client->clearSharedDirectory();
    m_pathEdit->clear();
    refreshStatus();
}

void SharedFolderDialog::handleWebdavChannelReady(bool ready)
{
    Q_UNUSED(ready);
    refreshStatus();
}

void SharedFolderDialog::refreshStatus()
{
    if (m_client == nullptr || !m_client->isWebdavChannelReady()) {
        m_statusLabel->setText(
            QStringLiteral("目录映射通道还没建立(取决于虚拟机侧是否支持,不受这边控制;"
                            "配置了目录之后仍然可以点\"开始共享\",通道建立后会自动生效)。"));
        return;
    }
    const QString current = m_client->sharedDirectory();
    if (current.isEmpty()) {
        m_statusLabel->setText(QStringLiteral("当前没有共享任何目录。"));
    } else {
        m_statusLabel->setText(QStringLiteral("正在共享: %1(%2)——具体虚拟机那边有没有真的挂载"
                                               "成功,需要到虚拟机里确认。")
                                    .arg(current, m_client->isSharedDirectoryReadOnly()
                                                       ? QStringLiteral("只读")
                                                       : QStringLiteral("可写")));
    }
}
