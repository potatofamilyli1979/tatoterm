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
#include "ssh/sshagent.h"

#include "style/theme.h"

SshKeysDialog::SshKeysDialog(QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(tr("SSH 密钥"));
    resize(780, 720);

    auto *body = new QWidget(this);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace2());

    auto *info = new QLabel(tr("密钥保存在 %1。生成的是 Ed25519，导入支持 OpenSSH/PEM 私钥。")
                                .arg(QDir::toNativeSeparators(sshkeymanager::defaultKeysDir())),
                            body);
    info->setWordWrap(true);
    layout->addWidget(info);

    m_table = new QTableWidget(0, 4, body);
    m_table->setHorizontalHeaderLabels({tr("名称"), tr("类型"), tr("口令"), tr("指纹")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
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
    m_setPassphrase = new QPushButton(tr("设置口令…"), body);
    theme::styleButton(m_setPassphrase, theme::ButtonVariant::Ghost);
    connect(m_setPassphrase, &QPushButton::clicked, this, &SshKeysDialog::setPassphrase);
    buttonRow->addWidget(m_setPassphrase);
    m_forgetPassphrase = new QPushButton(tr("忘记口令"), body);
    theme::styleButton(m_forgetPassphrase, theme::ButtonVariant::Ghost);
    connect(m_forgetPassphrase, &QPushButton::clicked, this, &SshKeysDialog::forgetPassphrase);
    buttonRow->addWidget(m_forgetPassphrase);
    buttonRow->addStretch(1);
    auto *close = new QPushButton(tr("关闭"), body);
    theme::styleButton(close, theme::ButtonVariant::Secondary);
    connect(close, &QPushButton::clicked, this, &SshKeysDialog::accept);
    buttonRow->addWidget(close);
    layout->addLayout(buttonRow);

    // ---- SSH agent / 硬件密钥（FIDO2/SK）----
    auto *agentTitle = new QLabel(tr("SSH Agent / 硬件密钥（FIDO2）"), body);
    QFont agentFont = agentTitle->font();
    agentFont.setBold(true);
    agentTitle->setFont(agentFont);
    layout->addWidget(agentTitle);
    m_agentHint = new QLabel(body);
    m_agentHint->setWordWrap(true);
    m_agentHint->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                   .arg(theme::cssRgba(theme::textAlpha(65))));
    layout->addWidget(m_agentHint);
    m_agentTable = new QTableWidget(0, 3, body);
    m_agentTable->setHorizontalHeaderLabels({tr("类型"), tr("指纹"), tr("注释")});
    m_agentTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_agentTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_agentTable->verticalHeader()->setVisible(false);
    m_agentTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_agentTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_agentTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_agentTable->setMaximumHeight(140);
    layout->addWidget(m_agentTable);
    auto *agentRow = new QHBoxLayout;
    auto *refreshAgent = new QPushButton(tr("刷新 agent 列表"), body);
    theme::styleButton(refreshAgent, theme::ButtonVariant::Ghost);
    connect(refreshAgent, &QPushButton::clicked, this, &SshKeysDialog::reloadAgentKeys);
    agentRow->addWidget(refreshAgent);
    agentRow->addStretch(1);
    layout->addLayout(agentRow);

    bodyLayout()->addWidget(body);
    m_credentials = new CredentialStore(this);
    reload();
    reloadAgentKeys();
}

void SshKeysDialog::reload()
{
    const int previousRow = m_table->currentRow();
    const QString previousPath = m_selectedPrivateKey;
    m_table->setRowCount(0);
    m_infos.clear();
    m_encrypted.clear();
    m_passphraseSaved.clear();
    m_selectedPrivateKey.clear();

    QDir dir(sshkeymanager::defaultKeysDir());
    const QFileInfoList entries = dir.entryInfoList({QStringLiteral("*.pub")}, QDir::Files, QDir::Name);
    for (const QFileInfo &entry : entries) {
        QString privatePath = entry.absoluteFilePath();
        if (privatePath.endsWith(QLatin1String(".pub")))
            privatePath.chop(4);
        const QString savedPassphrase =
            m_credentials->loadSync(sshkeymanager::passphraseRef(privatePath));
        SshKeyInfo info;
        QString error;
        if (sshkeymanager::inspect(privatePath, QString(), &info, &error)) {
            // 未加密：口令列显示 "—"；密钥链里即使有旧条目也不影响使用。
            appendRow(info, false, false);
            continue;
        }
        if (!savedPassphrase.isEmpty()
            && sshkeymanager::inspect(privatePath, savedPassphrase, &info, &error)) {
            appendRow(info, true, true);
            continue;
        }
        // 加密但没保存（或保存的口令不对）：.pub 是明文，至少把类型列出来。
        QFile pub(entry.absoluteFilePath());
        if (!pub.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        info.privatePath = privatePath;
        info.publicPath = entry.absoluteFilePath();
        info.publicKey = QString::fromUtf8(pub.readAll()).trimmed();
        info.type = info.publicKey.section(QLatin1Char(' '), 0, 0);
        info.fingerprint = tr("（已加密，需要口令）");
        info.encrypted = true;
        appendRow(info, true, false);
    }
    if (!previousPath.isEmpty()) {
        for (int row = 0; row < m_infos.size(); ++row) {
            if (m_infos.at(row).privatePath == previousPath) {
                m_table->selectRow(row);
                break;
            }
        }
    } else if (previousRow >= 0 && previousRow < m_table->rowCount()) {
        m_table->selectRow(previousRow);
    }
    updateSelection();
}

void SshKeysDialog::appendRow(const SshKeyInfo &info, bool encrypted, bool passphraseSaved)
{
    m_infos.append(info);
    m_encrypted.append(encrypted);
    m_passphraseSaved.append(passphraseSaved);
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    auto *name = new QTableWidgetItem(QFileInfo(info.privatePath).fileName());
    name->setToolTip(info.privatePath);
    m_table->setItem(row, 0, name);
    m_table->setItem(row, 1, new QTableWidgetItem(info.type));
    auto *passphrase = new QTableWidgetItem(encrypted ? (passphraseSaved ? tr("已保存") : tr("未保存"))
                                                      : QStringLiteral("—"));
    if (encrypted) {
        passphrase->setForeground(passphraseSaved ? theme::accent700() : QColor(160, 100, 40));
        passphrase->setToolTip(passphraseSaved ? tr("口令已存入系统密钥链，连接时自动使用")
                                             : tr("私钥有口令但没有保存；点「设置口令…」"));
    }
    m_table->setItem(row, 2, passphrase);
    auto *fingerprint = new QTableWidgetItem(info.fingerprint);
    fingerprint->setToolTip(info.fingerprint);
    m_table->setItem(row, 3, fingerprint);
    if (encrypted && !passphraseSaved)
        name->setForeground(QColor(160, 100, 40));
}

void SshKeysDialog::updateSelection()
{
    const int row = m_table->currentRow();
    const bool valid = row >= 0 && row < m_infos.size();
    m_selectedPrivateKey = valid ? m_infos.at(row).privatePath : QString();
    const bool encrypted = valid && row < m_encrypted.size() && m_encrypted.at(row);
    if (m_setPassphrase != nullptr)
        m_setPassphrase->setEnabled(encrypted);
    if (m_forgetPassphrase != nullptr)
        m_forgetPassphrase->setEnabled(encrypted && row < m_passphraseSaved.size()
                                       && m_passphraseSaved.at(row));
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
    reload();
    for (int row = 0; row < m_infos.size(); ++row) {
        if (m_infos.at(row).privatePath == info.privatePath) {
            m_table->selectRow(row);
            break;
        }
    }
}

void SshKeysDialog::setPassphrase()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_infos.size() || row >= m_encrypted.size() || !m_encrypted.at(row))
        return;
    bool ok = false;
    const QString passphrase = QInputDialog::getText(
        this, tr("设置私钥口令"), tr("输入 %1 的口令：").arg(QFileInfo(m_infos.at(row).privatePath).fileName()),
        QLineEdit::Password, QString(), &ok);
    if (!ok)
        return;
    if (passphrase.isEmpty()) {
        QMessageBox::warning(this, tr("口令不能为空"),
                             tr("要清除已保存的口令，请用「忘记口令」。"));
        return;
    }
    SshKeyInfo info;
    QString error;
    if (!sshkeymanager::inspect(m_infos.at(row).privatePath, passphrase, &info, &error)) {
        QMessageBox::warning(this, tr("口令验证失败"), error);
        return;
    }
    const QString path = m_infos.at(row).privatePath;
    m_credentials->store(sshkeymanager::passphraseRef(path), passphrase, nullptr);
    reload();
    for (int i = 0; i < m_infos.size(); ++i) {
        if (m_infos.at(i).privatePath == path) {
            m_table->selectRow(i);
            break;
        }
    }
}

void SshKeysDialog::forgetPassphrase()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_infos.size() || row >= m_passphraseSaved.size()
        || !m_passphraseSaved.at(row))
        return;
    const QString path = m_infos.at(row).privatePath;
    if (QMessageBox::question(this, tr("忘记口令"),
                              tr("从系统密钥链删除 %1 的口令？下次连接需要重新输入/导入。")
                                  .arg(QFileInfo(path).fileName()),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;
    m_credentials->remove(sshkeymanager::passphraseRef(path));
    reload();
    for (int i = 0; i < m_infos.size(); ++i) {
        if (m_infos.at(i).privatePath == path) {
            m_table->selectRow(i);
            break;
        }
    }
}

void SshKeysDialog::reloadAgentKeys()
{
    if (m_agentTable == nullptr || m_agentHint == nullptr)
        return;
    QString error;
    const QVector<SshAgentKey> keys = sshagent::listKeys(&error);
    m_agentTable->setRowCount(keys.size());
    bool hasHardware = false;
    for (int row = 0; row < keys.size(); ++row) {
        const SshAgentKey &key = keys.at(row);
        hasHardware = hasHardware || key.hardware;
        auto *type = new QTableWidgetItem(key.type);
        if (key.hardware)
            type->setForeground(theme::accent700());
        m_agentTable->setItem(row, 0, type);
        m_agentTable->setItem(row, 1, new QTableWidgetItem(key.fingerprint.isEmpty() ? QStringLiteral("—")
                                                                                   : key.fingerprint));
        m_agentTable->setItem(row, 2, new QTableWidgetItem(key.comment));
    }
    if (!error.isEmpty()) {
        m_agentHint->setText(tr("SSH agent 不可用：%1").arg(error));
    } else if (keys.isEmpty()) {
        m_agentHint->setText(tr("SSH agent 里没有密钥。FIDO2/SK 密钥的私钥在硬件里，"
                                "需要先加入 ssh-agent（例如 ssh-add ~/.ssh/id_ed25519_sk）。"
                                "注意：当前 libssh 后端的 agent 认证在部分环境仍不可用，"
                                "硬件密钥连接可能失败，请先用连接测试确认。"));
    } else {
        m_agentHint->setText(tr("agent 里有 %1 把密钥%2。FIDO2/SK 的私钥在硬件里；"
                                "当前 libssh 后端的 agent 认证仍有限制，硬件密钥连接可能失败。")
                                 .arg(keys.size())
                                 .arg(hasHardware ? tr("（含硬件密钥）") : QString()));
    }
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
