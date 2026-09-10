#include "terminal/sshsession.h"

#include <QAction>
#include <QLocale>
#include <QSettings>
#include <QMenu>
#include <QMessageBox>

#include "ssh/sftppanel.h"
#include "ssh/shellintegration.h"
#include "ssh/sshworker.h"
#include "terminal/experimental/termwidget.h"

namespace
{
// 设计稿状态栏那一段的格式：`↑ dist.zip · 18.4/48.2 MB` + `2.4 MB/s`。
// 总大小是 0（服务端没给 size，或者真的是空文件）时不显示 "/0 B" 这种没有
// 意义的分母，只报已传了多少。
QString formatTransfer(bool upload, const QString &name, quint64 done, quint64 total, double bytesPerSecond,
                        int queueRemaining)
{
    const QLocale locale;
    QString text = QStringLiteral("%1 %2 · %3")
                       .arg(upload ? QStringLiteral("↑") : QStringLiteral("↓"), name,
                            locale.formattedDataSize(static_cast<qint64>(done), 1,
                                                     QLocale::DataSizeTraditionalFormat));
    if (total > 0)
        text += QStringLiteral("/%1").arg(
            locale.formattedDataSize(static_cast<qint64>(total), 1, QLocale::DataSizeTraditionalFormat));
    if (bytesPerSecond > 0.0)
        text += QStringLiteral(" · %1/s").arg(locale.formattedDataSize(static_cast<qint64>(bytesPerSecond), 1,
                                                                        QLocale::DataSizeTraditionalFormat));
    if (queueRemaining > 0)
        text += QStringLiteral(" · 还有 %1 项").arg(queueRemaining);
    return text;
}

// 跳板机目标的字符串形式。libssh 的 SSH_OPTIONS_PROXYJUMP 收的就是 OpenSSH
// `-J` 那套语法：[user@]host[:port]。
QString formatJumpTarget(const QString &username, const QString &host, quint16 port)
{
    QString dest;
    if (!username.isEmpty())
        dest += username + QStringLiteral("@");
    dest += host;
    if (port != 0 && port != 22)
        dest += QStringLiteral(":") + QString::number(port);
    return dest;
}

QString displayTarget(const QString &username, const QString &host, quint16 port)
{
    QString dest;
    if (!username.isEmpty())
        dest += username + QStringLiteral("@");
    dest += host;
    if (port != 0 && port != 22)
        dest += QStringLiteral(":") + QString::number(port);
    return dest;
}
} // namespace

SshSession::SshSession(const SshConnectParams &params, QWidget *parent) : TerminalSessionBase(parent)
{
    // ssh 断开(认证失败、连接被拒、对端关闭)不自动关 tab——报错要留在画面上，
    // 见 TerminalSessionBase::setAutoCloseTabOnFinish() 的注释。
    setAutoCloseTabOnFinish(false);

    const QString title =
        params.displayName.isEmpty() ? displayTarget(params.username, params.host, params.port) : params.displayName;
    startExternalStream(title);

    SshWorker::ConnectParams wp;
    wp.host = params.host;
    wp.port = params.port != 0 ? params.port : 22;
    wp.username = params.username;
    wp.privateKeyPath = params.privateKeyPath;
    wp.password = params.password;
    wp.loginCommand = params.loginCommand;
    if (params.hasJumpHost) {
        wp.jumpHost = formatJumpTarget(params.jumpUsername, params.jumpHost, params.jumpPort);
        wp.jumpPrivateKeyPath = params.jumpPrivateKeyPath;
        wp.jumpPassword = params.jumpPassword;
    }

    TermWidget *term = termWidget();
    // 终端已经按控件尺寸算好了网格，把这个尺寸带给远端 pty——不带的话远端按
    // 默认 80x24 开，第一屏的换行位置就是错的。startExternalStream() 里
    // TermWidget::startExternal() 会立刻发一次 resizeRequested，下面接住它。
    wp.cols = 80;
    wp.rows = 24;

    m_worker = new SshWorker(wp, this);

    // 三处接线全部**带上下文对象 this**：SshWorker 的信号是从工作线程发出来
    // 的，省掉上下文对象的话 Qt 会在发射线程里直接调用，回调就跑在工作线程上
    // ——碰 GUI 对象是未定义行为。见 sshworker.h 里那段警告。
    connect(m_worker, &SshWorker::dataReceived, this,
            [term](const QByteArray &data) { term->feedIncoming(data); });
    connect(term, &TermWidget::outgoingData, this,
            [this](const QByteArray &data) { m_worker->sendData(data); });
    connect(term, &TermWidget::resizeRequested, this,
            [this](int cols, int rows) { m_worker->resizePty(cols, rows); });

    connect(m_worker, &SshWorker::connected, this, [this]() {
        setState(ConnectionState::Connected);
        // 用户显式开过 shell 集成才注入。默认关——往别人的 shell 里敲东西不是
        // 可以顺手替他决定的事。见 ssh/shellintegration.h。
        if (QSettings().value(QStringLiteral("ssh/shellIntegration"), false).toBool())
            m_worker->sendData(shellintegration::promptCommandLine().toUtf8());
    });
    connect(m_worker, &SshWorker::errorOccurred, this, [this, term](const QString &message) {
        // 错误直接画进终端画面，而不是弹对话框——交互规格要求状态只在 tab 标记、
        // 状态栏、会话内提示三处表达。红色 + 换行，跟远端输出区分开。
        term->feedIncoming(QStringLiteral("\r\n\033[1;31m%1\033[0m\r\n").arg(message).toUtf8());
        setState(ConnectionState::Failed);
    });
    // 用 lambda 而不是直接接 &TerminalSessionBase::notifySessionFinished：
    // 那个方法是 protected 的，从这里取成员函数指针不合法（protected 成员只能
    // 通过 this 访问，不能取地址给别人调）。
    connect(m_worker, &SshWorker::disconnected, this, [this]() { notifySessionFinished(); });
    connect(m_worker, &SshWorker::hostKeyConfirmationNeeded, this, &SshSession::confirmHostKey);

    // ── 远程文件面板 ──
    // 跟终端共用同一条 SSH 连接、同一个工作线程(libssh session 不是线程安全
    // 的，另开连接等于再认证一次)。默认收起：SFTP 通道是**第一次打开面板时**
    // 才建的，不打开就完全不碰远端，见 SshWorker::ensureSftp()。
    m_sftpPanel = new SftpPanel(m_worker, this);
    setSidePanel(m_sftpPanel);
    // 「跟随 cd」的信息来源：远端 shell 用 OSC 7 / OSC 3008 主动报的工作目录。
    // 不解析用户敲的 cd——pushd、脚本里的切换、符号链接那样全都对不上。远端
    // 没配上报的话这个信号永远不发，面板上那个开关就一直禁用并说明原因。
    connect(term, &TermWidget::workingDirectoryChanged, this,
            [this](const QString &path) { m_sftpPanel->setTerminalWorkingDirectory(path); });
    connect(m_sftpPanel, &SftpPanel::shellIntegrationRequested, this, [this]() {
        m_worker->sendData(shellintegration::promptCommandLine().toUtf8());
    });
    connect(m_sftpPanel, &SftpPanel::terminalCdRequested, this, [this](const QString &path) {
        // 显式的"在终端中进入"才往终端敲字——树里双击目录只是打开它。
        // 单引号包住并转义单引号本身，路径里有空格/引号也不会跑偏。
        QString quoted = path;
        quoted.replace(QStringLiteral("'"), QStringLiteral("'\\''"));
        m_worker->sendData(QStringLiteral("cd '%1'\n").arg(quoted).toUtf8());
    });
    connect(m_worker, &SshWorker::sftpReady, this, [this](int version) {
        m_sftpStatus = QStringLiteral("SFTP 已连接 · v%1").arg(version);
        emit extraStatusChanged(m_sftpStatus);
    });
    connect(m_worker, &SshWorker::sftpFailed, this, [this](const QString &operation, const QString &message) {
        // 只有"通道建不起来"才改状态栏；单次列目录失败是面板自己的事(它会在
        // 树里就地提示)，不该把状态栏那一段也变成红字。
        if (operation != QStringLiteral("init"))
            return;
        m_sftpStatus = QStringLiteral("SFTP 不可用：%1").arg(message);
        emit extraStatusChanged(m_sftpStatus);
    });
    connect(m_worker, &SshWorker::disconnected, this, [this]() {
        m_sftpStatus.clear();
        emit extraStatusChanged(m_sftpStatus);
        m_transferText.clear();
        m_transferPercent = -1;
        emit transferStatusChanged();
    });

    // 传输进度就地显示在状态栏，不弹独立窗口（设计稿 9a）。
    connect(m_worker, &SshWorker::sftpTransferProgress, this,
            [this](bool upload, const QString &name, quint64 done, quint64 total, double speed, int remaining) {
                m_transferText = formatTransfer(upload, name, done, total, speed, remaining);
                // 总大小拿不到时不编造进度：进度条停在 0，文字如实报已传字节数。
                m_transferPercent =
                    total > 0 ? static_cast<int>(done * 100 / total) : 0;
                emit transferStatusChanged();
            });
    connect(m_worker, &SshWorker::sftpTransferFinished, this, [this](bool ok, const QString &message) {
        m_transferPercent = -1;
        m_transferText.clear();
        emit transferStatusChanged();
        if (!ok && !message.isEmpty()) {
            // 失败/取消如实说，但不弹对话框——交互规格要求状态只在 tab 标记、
            // 状态栏、会话内提示三处表达。挂到 SFTP 那一段上，用户下一次操作
            // 之前一直看得见。
            m_sftpStatus = QStringLiteral("传输%1").arg(message);
            emit extraStatusChanged(m_sftpStatus);
        }
    });

    m_worker->start();
}

void SshSession::cancelTransfer()
{
    if (m_worker != nullptr)
        m_worker->cancelSftpTransfers();
}

void SshSession::appendContextMenuActions(QMenu *menu)
{
    // 设计稿 9a "01 入口"：状态栏按钮、Ctrl+⇧+B、终端右键这三个入口指向同一个
    // 开关，所以这里是 checkable 而不是"打开面板"这种单向动作。
    menu->addSeparator();
    QAction *action = menu->addAction(QStringLiteral("远程文件管理\tCtrl+⇧+B"));
    action->setCheckable(true);
    action->setChecked(sidePanelVisible());
    connect(action, &QAction::triggered, this, [this](bool checked) { setSidePanelVisible(checked); });

    QAction *sideAction = menu->addAction(sidePanelOnLeft() ? QStringLiteral("文件面板放到右侧")
                                                            : QStringLiteral("文件面板放到左侧"));
    sideAction->setEnabled(sidePanelVisible());
    connect(sideAction, &QAction::triggered, this, [this]() { setSidePanelOnLeft(!sidePanelOnLeft()); });
}

SshSession::~SshSession()
{
    // 先主动停线程再让成员析构——SshWorker 的析构函数里也会 requestStop+wait，
    // 但那时候 this 的派生部分已经析构完了，如果工作线程正好在这一刻发信号，
    // 接收方(this)的类型信息已经不完整。跟 SessionView::disconnectSession()
    // 那条注释里 SPICE 踩过的坑是同一类问题。
    if (m_worker != nullptr)
        m_worker->requestStop();
}

void SshSession::disconnectSession()
{
    if (m_worker != nullptr)
        m_worker->requestStop();
}

void SshSession::confirmHostKey(SshWorker::HostKeyStatus status, const QString &fingerprint)
{
    // 指纹变化是**阻断性**的：交互规格"主机指纹变化"一条要求默认拒绝、接受要
    // 再次确认并写审计日志。这一轮先做到"默认拒绝 + 明确说明风险"，审计日志
    // 那半接 TrustStore 是后续工作（那个类已经有 listAuditLogEntries()）。
    QString text;
    QMessageBox::StandardButton defaultButton = QMessageBox::No;
    switch (status) {
    case SshWorker::HostKeyStatus::Unknown:
        text = QStringLiteral("第一次连接这台主机，无法验证它的身份。\n\n指纹：%1\n\n要信任并继续吗？")
                   .arg(fingerprint);
        defaultButton = QMessageBox::Yes; // 首次连接是常规操作，默认可以继续
        break;
    case SshWorker::HostKeyStatus::Changed:
        text = QStringLiteral("⚠ 这台主机的指纹**变了**。\n\n新指纹：%1\n\n"
                               "这可能是服务器重装过，也可能是有人在中间冒充它。"
                               "不确定的话请先跟管理员核对指纹，不要继续。")
                   .arg(fingerprint);
        break;
    case SshWorker::HostKeyStatus::Other:
        text = QStringLiteral("这台主机换了一种密钥类型，本地记录的是另一种。\n\n指纹：%1\n\n"
                               "同样可能是中间人。要继续吗？")
                   .arg(fingerprint);
        break;
    default:
        text = QStringLiteral("无法校验主机指纹。要继续吗？");
        break;
    }

    const auto reply = QMessageBox::question(this, QStringLiteral("主机身份确认"), text,
                                              QMessageBox::Yes | QMessageBox::No, defaultButton);
    const bool accepted = reply == QMessageBox::Yes;
    // 只有首次连接才写进 known_hosts。指纹**变化**的情况即使用户这次选择继续，
    // 也不自动改写本地记录——那等于把警告永久消掉了，下次真出问题就没人提醒。
    m_worker->answerHostKey(accepted, accepted && status == SshWorker::HostKeyStatus::Unknown);
}
