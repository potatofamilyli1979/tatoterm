#include "app/sshkeysdialog.h"

#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "core/credentialstore.h"

#include "style/theme.h"

SshKeysDialog::SshKeysDialog(QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(tr("SSH 密钥"));
    resize(720, 460);

    auto *body = new QWidget(this);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace2());

    auto *info = new QLabel(tr("密钥保存在 %1。生成的是 Ed25519，导入支持 OpenSSH/PEM 私钥。")
                                .arg(QDir::toNativeSeparators(sshkeymanager::defaultKeysDir())),
                            body);
    info->setWordWrap(true);
    layout->addWidget(info);

    m_table = new QTableWidget(0, 3, body);
    m_table->setHorizontalHeaderLabels({tr("名称"), tr("类型"), tr("指纹")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &SshKeysDialog::updateSelection);
    layout->addWidget(m_table, 1);

    auto *buttonRow = new QHBoxLayout();
    auto *generate = new QPushButton(tr("生成新密钥…"), body);
    theme::styleButton(generate, theme::ButtonVariant::Primary);
    connect(generate, &QPushButton::clicked, this, &SshKeysDialog::generateKey);
    buttonRow->addWidget(generate);
    auto *import = new QPushButton(tr("导入私钥…"), body);
    theme::styleButton(import, theme::ButtonVariant::Secondary);
    connect(import, &QPushButton::clicked, this, &SshKeysDialog::importKey);
    buttonRow->addWidget(import);
    auto *copy = new QPushButton(tr("复制公钥"), body);
    theme::styleButton(copy, theme::ButtonVariant::Ghost);
    connect(copy, &QPushButton::clicked, this, &SshKeysDialog::copyPublicKey);
    buttonRow->addWidget(copy);
    auto *install = new QPushButton(tr("复制安装命令"), body);
    theme::styleButton(install, theme::ButtonVariant::Ghost);
    connect(install, &QPushButton::clicked, this, &SshKeysDialog::copyInstallCommand);
    buttonRow->addWidget(install);
    buttonRow->addStretch(1);
    auto *close = new QPushButton(tr("关闭"), body);
    theme::styleButton(close, theme::ButtonVariant::Secondary);
    connect(close, &QPushButton::clicked, this, &SshKeysDialog::accept);
    buttonRow->addWidget(close);
    layout->addLayout(buttonRow);

    bodyLayout()->addWidget(body);
    m_credentials = new CredentialStore(this);
    reload();
}

void SshKeysDialog::reload()
{
    m_table->setRowCount(0);
    m_infos.clear();
    m_selectedPrivateKey.clear();

    QDir dir(sshkeymanager::defaultKeysDir());
    const QFileInfoList entries = dir.entryInfoList({QStringLiteral("*.pub")}, QDir::Files, QDir::Name);
    for (const QFileInfo &entry : entries) {
        QString privatePath = entry.absoluteFilePath();
        if (privatePath.endsWith(QLatin1String(".pub")))
            privatePath.chop(4);
        SshKeyInfo info;
        QString error;
        if (sshkeymanager::inspect(privatePath, QString(), &info, &error)) {
            appendRow(info, false);
        } else {
            // 加密私钥没口令读不了，但 .pub 是明文：至少把类型和名字列出来。
            QFile pub(entry.absoluteFilePath());
            if (!pub.open(QIODevice::ReadOnly | QIODevice::Text))
                continue;
            info.privatePath = privatePath;
            info.publicPath = entry.absoluteFilePath();
            info.publicKey = QString::fromUtf8(pub.readAll()).trimmed();
            info.type = info.publicKey.section(QLatin1Char(' '), 0, 0);
            info.fingerprint = tr("（已加密，需要口令）");
            info.encrypted = true;
            appendRow(info, true);
        }
    }
}

void SshKeysDialog::appendRow(const SshKeyInfo &info, bool encrypted)
{
    m_infos.append(info);
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    auto *name = new QTableWidgetItem(QFileInfo(info.privatePath).fileName());
    name->setToolTip(info.privatePath);
    m_table->setItem(row, 0, name);
    m_table->setItem(row, 1, new QTableWidgetItem(info.type));
    auto *fingerprint = new QTableWidgetItem(info.fingerprint);
    fingerprint->setToolTip(info.fingerprint);
    m_table->setItem(row, 2, fingerprint);
    if (encrypted)
        name->setForeground(QColor(160, 100, 40));
}

void SshKeysDialog::updateSelection()
{
    const int row = m_table->currentRow();
    m_selectedPrivateKey = (row >= 0 && row < m_infos.size()) ? m_infos.at(row).privatePath : QString();
}

void SshKeysDialog::generateKey()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("生成新密钥"), tr("密钥文件名："),
                                               QLineEdit::Normal, QStringLiteral("id_ed25519_tatoterm"), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    const QString passphrase = QInputDialog::getText(this, tr("生成新密钥"),
                                                     tr("口令（可留空）："), QLineEdit::Password, QString(), &ok);
    if (!ok)
        return;

    SshKeyInfo info;
    QString error;
    if (!sshkeymanager::generate(name.trimmed(), passphrase, &info, &error)) {
        QMessageBox::warning(this, tr("生成失败"), error);
        return;
    }
    if (!passphrase.isEmpty())
        m_credentials->store(sshkeymanager::passphraseRef(info.privatePath), passphrase, nullptr);
    reload();
    for (int row = 0; row < m_infos.size(); ++row) {
        if (m_infos.at(row).privatePath == info.privatePath) {
            m_table->selectRow(row);
            break;
        }
    }
    QMessageBox::information(this, tr("已生成"),
                             tr("私钥：%1\n公钥：%2\n\n可以把公钥追加到服务器的 ~/.ssh/authorized_keys。")
                                 .arg(QDir::toNativeSeparators(info.privatePath),
                                      QDir::toNativeSeparators(info.publicPath)));
}

void SshKeysDialog::importKey()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("导入 SSH 私钥"),
                                                      sshkeymanager::defaultKeysDir(),
                                                      tr("所有文件 (*)"));
    if (path.isEmpty())
        return;
    SshKeyInfo info;
    QString error;
    if (!sshkeymanager::inspect(path, QString(), &info, &error)) {
        bool ok = false;
        const QString passphrase = QInputDialog::getText(this, tr("私钥口令"),
                                                         tr("这把私钥有口令，输入口令："),
                                                         QLineEdit::Password, QString(), &ok);
        if (!ok)
            return;
        if (!sshkeymanager::inspect(path, passphrase, &info, &error)) {
            QMessageBox::warning(this, tr("导入失败"), error);
            return;
        }
        // 口令记进系统密钥链，连接时 SshWorker 会自动用它。
        m_credentials->store(sshkeymanager::passphraseRef(path), passphrase, nullptr);
    }
    appendRow(info, false);
    m_table->selectRow(m_table->rowCount() - 1);
}

void SshKeysDialog::copyPublicKey()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_infos.size())
        return;
    const QString publicKey = sshkeymanager::readPublicKey(m_infos.at(row).privatePath);
    if (publicKey.isEmpty())
        return;
    QGuiApplication::clipboard()->setText(publicKey);
    QMessageBox::information(this, tr("已复制"), tr("公钥已复制到剪贴板。"));
}


void SshKeysDialog::copyInstallCommand()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_infos.size())
        return;
    const QString publicKey = sshkeymanager::readPublicKey(m_infos.at(row).privatePath);
    if (publicKey.isEmpty())
        return;
    QString escaped = publicKey;
    escaped.replace(QStringLiteral("'"), QStringLiteral("'\\''"));
    const QString command =
        QStringLiteral("mkdir -p ~/.ssh && chmod 700 ~/.ssh && "
                       "{ grep -qxF '%1' ~/.ssh/authorized_keys 2>/dev/null || "
                       "echo '%1' >> ~/.ssh/authorized_keys; } && chmod 600 ~/.ssh/authorized_keys")
            .arg(escaped);
    QGuiApplication::clipboard()->setText(command);
    QMessageBox::information(this, tr("已复制"),
                             tr("安装命令已复制到剪贴板，在目标服务器的终端里粘贴执行即可。"));
}
