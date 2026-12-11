#include "terminal/sshsession.h"

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QDebug>
#include <QLocale>
#include <QSettings>
#include <QMenu>
#include <QMessageBox>

#include "app/monitorpanel.h"
#include "app/trayicon.h"
#include "app/batchrunner.h"
#include "app/hostkeydialog.h"
#include "app/sshparams.h"
#include "ssh/sftppanel.h"
#include "ssh/shellintegration.h"
#include "core/credentialstore.h"
#include "ssh/sshworker.h"
#include "ssh/tunneldialog.h"
#include "ssh/tunnelmanager.h"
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
        text += QCoreApplication::translate("SshSession", " · 还有 %1 项").arg(queueRemaining);
    return text;
}

// 跳板机目标的字符串形式见 ssh/sshjumpauth.h（跟「测试连接」共用同一份拼法）。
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

SshSession::SshSession(const SshConnectParams &params, CredentialStore *credentials, QWidget *parent)
    : TerminalSessionBase(credentials, parent)
{
    // ssh 断开(认证失败、连接被拒、对端关闭)不自动关 tab——报错要留在画面上，
    // 见 TerminalSessionBase::setAutoCloseTabOnFinish() 的注释。
    setAutoCloseTabOnFinish(false);
    m_savedTunnels = params.tunnelRules;

    const QString logTarget = displayTarget(params.username, params.host, params.port);
    const QString title = params.displayName.isEmpty() ? logTarget : params.displayName;
    startExternalStream(title);

    // 参数拼装跟 SessionWindow 的新建会话、批量执行共用一份（app/sshparams），
    // 避免代理/跳板机/密钥口令这套逻辑三处各写一遍。
    SshWorker::ConnectParams wp = sshWorkerParamsFromSessionParams(params, credentialStore());
    // Agent 转发只对交互式会话开启；批量执行/部署/助手工具走的是另一条
    // worker 路径，ConnectParams 默认 false，不会被这个全局设置影响。
    // SSH_AUTH_SOCK 是转发的前提：没有本机 agent socket 时不要向服务器
    // 发一个注定失败的请求。
    wp.forwardAgent = QSettings().value(QStringLiteral("security/sshAgentForwarding"), false).toBool()
                      && !qEnvironmentVariableIsEmpty("SSH_AUTH_SOCK");
    m_toolParams = wp;
    m_toolParams.execCommand.clear();
    // 助手工具/部署等一次性 exec 连接不继承 agent 转发：它们没有交互式
    // 风险提示，也不该获得长期借用本机密钥的能力。
    m_toolParams.forwardAgent = false;
    enableAssistantTools();

    TermWidget *term = termWidget();
    m_worker = new SshWorker(wp, this);
    // 端口转发：GUI 侧的本地监听/SOCKS/本机连接由它管，通道那一半在 worker。
    // 规则不持久化——关掉这个 tab，manager 跟着 SshSession 一起销毁，worker
    // 线程退出时把所有通道和远端监听收掉。
    m_tunnelManager = new SshTunnelManager(m_worker, this);
    connect(m_tunnelManager, &SshTunnelManager::changed, this, &SshSession::tunnelsChanged);

    // 三处接线全部**带上下文对象 this**：SshWorker 的信号是从工作线程发出来
    // 的，省掉上下文对象的话 Qt 会在发射线程里直接调用，回调就跑在工作线程上
    // ——碰 GUI 对象是未定义行为。见 sshworker.h 里那段警告。
    connect(m_worker, &SshWorker::dataReceived, this,
            [term](const QByteArray &data) { term->feedIncoming(data); });
    connect(term, &TermWidget::outgoingData, this,
            [this](const QByteArray &data) { m_worker->sendData(data); });
    connect(term, &TermWidget::resizeRequested, this,
            [this](int cols, int rows) { m_worker->resizePty(cols, rows); });

    connect(m_worker, &SshWorker::connected, this, [this, logTarget]() {
        qInfo().noquote() << "[sshsession] 已连接:" << logTarget;
        setState(ConnectionState::Connected);
        // 配置里保存的端口转发：连上就拉起来。放在 setState 之后——状态已经
        // 是"已连接"，规则失败不该把会话改成失败。
        startSavedTunnels(termWidget());
        // 用户显式开过 shell 集成才注入。默认关——往别人的 shell 里敲东西不是
        // 可以顺手替他决定的事。见 ssh/shellintegration.h。
        if (shellintegration::enabled())
            m_worker->sendData(shellintegration::promptCommandLine().toUtf8());
    });
    connect(m_worker, &SshWorker::errorOccurred, this, [this, term, logTarget](const QString &message) {
        // 错误直接画进终端画面，而不是弹对话框——交互规格要求状态只在 tab 标记、
        // 状态栏、会话内提示三处表达。红色 + 换行，跟远端输出区分开。
        term->feedIncoming(QStringLiteral("\r\n\033[1;31m%1\033[0m\r\n").arg(message).toUtf8());
        // 同时落一份到应用日志：原来只有终端画面里有原因，tab 一关就查不到了，
        // 用户反馈"连接失败"时日志里一条线索都没有。只记目标(不含任何凭据)和
        // libssh 的原始错误文本。
        qWarning().noquote() << "[sshsession] 连接失败:" << logTarget << "-" << message;
        setState(ConnectionState::Failed);
    });
    // 用 lambda 而不是直接接 &TerminalSessionBase::notifySessionFinished：
    // 那个方法是 protected 的，从这里取成员函数指针不合法（protected 成员只能
    // 通过 this 访问，不能取地址给别人调）。
    connect(m_worker, &SshWorker::disconnected, this, [this]() { notifySessionFinished(); });
    connect(m_worker, &SshWorker::hostKeyConfirmationNeeded, this, &SshSession::confirmHostKey);
    // TOTP/2FA：服务器通过 keyboard-interactive 要验证码时，worker 会阻塞等
    // 这个对话框返回；connect 带 this 上下文，保证槽在 GUI 线程执行。
    connect(m_worker, &SshWorker::keyboardInteractivePrompt, this,
            &SshSession::promptKeyboardInteractive);
    // 系统探测结果原样往上传——SshSession 不碰存储（它连 profile id 都不知道），
    // 落库和刷新界面是 SessionWindow 的事。
    connect(m_worker, &SshWorker::hostFactsDetected, this, &SshSession::hostFactsDetected);
    // 会话内监控：worker 每 ~2 秒吐一块原始采样，解析/差值计算在
    // core/monitorstats.cpp（纯函数，有单测）。摘要文字只在真的变了之后
    // 发信号，避免状态栏每 2 秒重排一次。
    connect(m_worker, &SshWorker::monitorSample, this, [this](const QString &block) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const MonitorStats stats = m_monitorParser.update(block, now);
        m_monitorHistory.append(stats, now);
        m_lastMonitorStats = stats;

        // 阈值告警：一个超限事件只报一次（掉回阈值以下才重新武装），并且有
        // 5 分钟冷却。通知是系统托盘的；没有托盘就只留在面板里。
        const MonitorThresholds thresholds = monitorThresholdsFromSettings();
        const QVector<MonitorMetric> alerts = m_monitorAlerts.update(stats, thresholds, now);
        for (MonitorMetric metric : alerts) {
            double value = 0.0;
            int threshold = 0;
            switch (metric) {
            case MonitorMetric::Cpu:
                value = stats.cpuPercent;
                threshold = thresholds.cpu;
                break;
            case MonitorMetric::Memory:
                value = stats.memPercent();
                threshold = thresholds.memory;
                break;
            case MonitorMetric::Disk:
                value = stats.diskPercent();
                threshold = thresholds.disk;
                break;
            }
            const QString body =
                tr("%1 已达到 %2%（告警阈值 %3%）。").arg(monitorMetricLabel(metric)).arg(qRound(value)).arg(threshold);
            if (TrayIcon *tray = TrayIcon::instance())
                tray->notify(tr("%1 · 监控告警").arg(tabTitle()), body);
            qWarning().noquote() << "[sshsession] 监控告警:" << body;
        }

        if (m_monitorPanel != nullptr)
            m_monitorPanel->setData(stats, m_monitorHistory.samples());

        const QString text = stats.summary();
        if (text == m_monitorText)
            return;
        m_monitorText = text;
        emit monitorChanged();
    });

    // ── 远程文件面板 ──
    // 跟终端共用同一条 SSH 连接、同一个工作线程(libssh session 不是线程安全
    // 的，另开连接等于再认证一次)。默认收起：SFTP 通道是**第一次打开面板时**
    // 才建的，不打开就完全不碰远端，见 SshWorker::ensureSftp()。
    m_sftpPanel = new SftpPanel(m_worker, this);
    // 文件页插在 AI 前面（AI 是基类构造时加的，index 0），状态栏按钮的顺序
    // 也跟这个一致：远程文件、AI。
    insertSidePanelTab(0, m_sftpPanel, tr("远程文件"), true);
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
        m_sftpStatus = tr("SFTP 已连接 · v%1").arg(version);
        emit extraStatusChanged(m_sftpStatus);
    });
    connect(m_worker, &SshWorker::sftpFailed, this, [this](const QString &operation, const QString &message) {
        // 只有"通道建不起来"才改状态栏；单次列目录失败是面板自己的事(它会在
        // 树里就地提示)，不该把状态栏那一段也变成红字。
        if (operation != QStringLiteral("init"))
            return;
        m_sftpStatus = tr("SFTP 不可用：%1").arg(message);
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
            [this](bool upload, const QString &name, quint64 done, quint64 total, double speed, int remaining,
                   int itemId) {
                Q_UNUSED(itemId) // 面板的队列用它认行，状态栏只要文字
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
            m_sftpStatus = tr("传输%1").arg(message);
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
    QAction *action = menu->addAction(tr("远程文件管理\tCtrl+⇧+B"));
    action->setCheckable(true);
    action->setChecked(sidePanelVisible());
    connect(action, &QAction::triggered, this, [this](bool checked) { setSidePanelVisible(checked); });

    QAction *sideAction = menu->addAction(sidePanelOnLeft() ? tr("文件面板放到右侧")
                                                            : tr("文件面板放到左侧"));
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

void SshSession::promptKeyboardInteractive(const QString &name, const QString &instruction,
                                             const QStringList &prompts, const QVector<int> &echoFlags)
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("SSH 验证"));
    dialog.setModal(true);
    auto *layout = new QVBoxLayout(&dialog);

    if (!name.isEmpty()) {
        auto *nameLabel = new QLabel(name, &dialog);
        nameLabel->setWordWrap(true);
        layout->addWidget(nameLabel);
    }
    if (!instruction.isEmpty()) {
        auto *instructionLabel = new QLabel(instruction, &dialog);
        instructionLabel->setWordWrap(true);
        layout->addWidget(instructionLabel);
    }

    auto *form = new QFormLayout();
    QVector<QLineEdit *> edits;
    for (int i = 0; i < prompts.size(); ++i) {
        auto *edit = new QLineEdit(&dialog);
        const bool echo = i < echoFlags.size() && echoFlags.at(i) != 0;
        if (!echo)
            edit->setEchoMode(QLineEdit::Password);
        edit->setAccessibleName(prompts.at(i).isEmpty() ? tr("验证码") : prompts.at(i));
        form->addRow(prompts.at(i).isEmpty() ? tr("验证码") : prompts.at(i), edit);
        edits.append(edit);
    }
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (!edits.isEmpty())
        edits.first()->setFocus();

    if (dialog.exec() != QDialog::Accepted) {
        if (m_worker != nullptr)
            m_worker->answerKeyboardInteractive(false, {});
        return;
    }

    QStringList answers;
    answers.reserve(edits.size());
    for (QLineEdit *edit : edits)
        answers.append(edit->text());
    if (m_worker != nullptr)
        m_worker->answerKeyboardInteractive(true, answers);
}

void SshSession::confirmHostKey(SshWorker::HostKeyStatus status, const QString &newFingerprint,
                                const QString &oldFingerprint, const QString &host, quint16 port)
{
    // 指纹变化是**阻断性**的：交互规格"主机指纹变化"要求默认拒绝、接受要
    // 再次确认并写审计日志。强提示对话框里旧/新指纹并列；Changed/Other
    // 必须勾选"已核对"才能继续，更新 known_hosts 还要额外勾选。
    HostKeyDialog dialog(status, host, port, newFingerprint, oldFingerprint, this);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    // 首次连接默认记住；变化场景默认**不**改写 known_hosts，避免把警告
    // 永久消掉，除非用户明确勾选"同时更新"。
    m_worker->answerHostKey(accepted, accepted && dialog.remember());
    emit hostKeyDecision(status, oldFingerprint, newFingerprint, accepted, host, port);
}

int SshSession::tunnelCount() const
{
    return m_tunnelManager != nullptr ? m_tunnelManager->activeCount() : 0;
}

void SshSession::startSavedTunnels(TermWidget *term)
{
    if (m_savedTunnelsStarted || m_savedTunnels.isEmpty() || m_tunnelManager == nullptr)
        return;
    m_savedTunnelsStarted = true;

    QStringList failures;
    for (const TunnelRule &rule : m_savedTunnels) {
        QString error;
        if (m_tunnelManager->addRule(rule, &error) == 0) {
            failures.append(tr("%1：%2").arg(rule.describe(), error));
            // 规则失败最常见的原因是本地端口被占（比如另一条连接也配了
            // 3307），这种错误只有在这里和隧道弹窗里能看到。
            qWarning().noquote() << "[sshsession] 端口转发自动启动失败:" << rule.describe() << "-"
                                 << error;
        }
    }
    if (!failures.isEmpty() && term != nullptr) {
        term->feedIncoming(QStringLiteral("\r\n\033[1;33m%1\033[0m\r\n")
                               .arg(tr("端口转发没有全部启动：\n%1").arg(failures.join(QLatin1Char('\n'))))
                               .toUtf8());
    }
}

void SshSession::showMonitor()
{
    if (m_monitorPanel == nullptr) {
        m_monitorPanel = new MonitorPanel(tabTitle(), this);
        m_monitorPanel->setAttribute(Qt::WA_DeleteOnClose);
        m_monitorPanel->setData(m_lastMonitorStats, m_monitorHistory.samples());
    }
    m_monitorPanel->show();
    m_monitorPanel->raise();
    m_monitorPanel->activateWindow();
}

QString SshSession::recordingTarget() const
{
    QString target = m_toolParams.username.isEmpty()
                         ? m_toolParams.host
                         : QStringLiteral("%1@%2").arg(m_toolParams.username, m_toolParams.host);
    if (m_toolParams.port != 0 && m_toolParams.port != 22)
        target += QStringLiteral(":%1").arg(m_toolParams.port);
    return target;
}

bool SshSession::runAssistantTool(const QString &command, AssistantToolDone done)
{
    if (m_toolRunner != nullptr) {
        if (done)
            done(false, -1, tr("已有一个 AI 工具在执行，等它结束再试。"));
        return false;
    }
    // 工具走一条新的短连接：终端/监控/SFTP 都在原来那条连接上，不能为了
    // 跑一条 cat/df 去抢它们的 channel。BatchRunner 已经处理好一次性
    // exec、超时（60 秒）和清理。
    m_toolRunner = new BatchRunner(this);
    BatchRunner *runner = m_toolRunner;
    connect(runner, &BatchRunner::finished, this, [this, runner, done]() {
        const QVector<BatchResult> results = runner->results();
        m_toolRunner = nullptr;
        runner->deleteLater();
        if (results.isEmpty()) {
            if (done)
                done(false, -1, tr("工具没有返回结果。"));
            return;
        }
        const BatchResult &result = results.first();
        QString output = result.stdoutText;
        if (!result.stderrText.isEmpty()) {
            if (!output.isEmpty())
                output += QStringLiteral("\n");
            output += result.stderrText;
        }
        if (!result.error.isEmpty()) {
            if (!output.isEmpty())
                output += QStringLiteral("\n");
            output = result.error + (output.isEmpty() ? QString() : QStringLiteral("\n") + output);
        }
        const bool ok = result.state == BatchResult::State::Success;
        if (done)
            done(ok, result.exitCode, output.trimmed());
    });
    BatchTarget target;
    target.name = tabTitle();
    target.params = m_toolParams;
    runner->start({target}, command, 1, 60);
    return true;
}

void SshSession::showTunnels()
{
    if (m_tunnelManager == nullptr)
        return;
    if (m_tunnelDialog == nullptr) {
        // 非模态：配隧道的时候终端还能用；关掉弹窗隧道继续跑，再点按钮会
        // 重新打开一个新的（QPointer 已经置空）。
        m_tunnelDialog = new TunnelDialog(m_tunnelManager, tabTitle(), this);
        m_tunnelDialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_tunnelDialog->show();
    m_tunnelDialog->raise();
    m_tunnelDialog->activateWindow();
}
