#include "connectionmanager/sshtestdialog.h"

#include <QColor>
#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

#include <utility>

#include "app/sshkeyboardinteractiveprompt.h"
#include "style/theme.h"

SshTestDialog::SshTestDialog(SshConnectionTester::TestParams params, QWidget *parent)
    : FramelessDialog(parent), m_params(std::move(params))
{
    setWindowTitle(tr("测试连接"));
    setFixedSize(600, 460);

    buildUi();
    // 先把窗口画出来再开测：不然要等线程起来、甚至等超时之后才看到窗口，
    // 用户会以为点了没反应。
    QTimer::singleShot(0, this, &SshTestDialog::startTest);
}

SshTestDialog::~SshTestDialog()
{
    // 正常路径下测试已经结束（reject() 会拦住"还在跑就关窗"）。这里只是兜底：
    // 让工作线程尽快退出，不在析构里阻塞 UI。测试对象没有父对象，跑完自己
    // deleteLater（见 startTest()）。
    if (m_tester != nullptr)
        m_tester->requestStop();
}

void SshTestDialog::buildUi()
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4() + 6, theme::kSpace4(), theme::kSpace4() + 6, theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    const quint16 port = m_params.port != 0 ? m_params.port : 22;
    const QString target =
        m_params.username.isEmpty()
            ? QStringLiteral("%1:%2").arg(m_params.host).arg(port)
            : QStringLiteral("%1@%2:%3").arg(m_params.username, m_params.host).arg(port);
    auto *targetLabel = new QLabel(tr("测试目标：%1").arg(target), this);
    targetLabel->setFont(theme::monoFont(10));
    theme::styleDynamic(targetLabel, [targetLabel]() {
        targetLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(75))));
    });
    layout->addWidget(targetLabel);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setFont(theme::headingFont(13));
    // 结果色会随测试阶段变化，颜色本身又要跟着深浅色主题换，所以只在这里
    // 注册一次"按当前主题重刷"的钩子，具体状态由 setStatus() 设置。
    theme::styleDynamic(m_statusLabel, [this]() { applyStatusStyle(); });
    layout->addWidget(m_statusLabel);

    m_log = new QTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setFont(theme::monoFont(9));
    m_log->setMinimumHeight(240);
    layout->addWidget(m_log, 1);

    // ---- 底部按钮 ----
    auto *footer = new QWidget(this);
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(0, 0, 0, 0);
    footerLayout->setSpacing(theme::kSpace2());

    m_retestButton = new QPushButton(tr("重新测试"), footer);
    theme::styleButton(m_retestButton, theme::ButtonVariant::Secondary);
    m_retestButton->setEnabled(false);
    connect(m_retestButton, &QPushButton::clicked, this, &SshTestDialog::startTest);
    footerLayout->addWidget(m_retestButton);
    footerLayout->addStretch(1);

    m_closeButton = new QPushButton(tr("取消"), footer);
    theme::styleButton(m_closeButton, theme::ButtonVariant::Primary);
    connect(m_closeButton, &QPushButton::clicked, this, &SshTestDialog::reject);
    footerLayout->addWidget(m_closeButton);

    layout->addWidget(footer);
}

void SshTestDialog::setStatus(const QString &text, StatusKind kind)
{
    m_statusKind = kind;
    m_statusLabel->setText(text);
    applyStatusStyle();
}

void SshTestDialog::applyStatusStyle()
{
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(statusColor(m_statusKind))));
}

QColor SshTestDialog::statusColor(StatusKind kind) const
{
    const bool dark = theme::bg().lightnessF() < 0.5;
    switch (kind) {
    case StatusKind::Success:
        return dark ? QColor(0x4c, 0xc0, 0x6a) : QColor(0x1e, 0x7b, 0x43);
    case StatusKind::Warning:
        return dark ? QColor(0xe0, 0xa9, 0x3b) : QColor(0x9a, 0x67, 0x00);
    case StatusKind::Error:
        return dark ? QColor(0xe8, 0x66, 0x5e) : QColor(0xc0, 0x39, 0x2b);
    case StatusKind::Info:
        break;
    }
    return theme::accent();
}

void SshTestDialog::startTest()
{
    if (m_tester != nullptr)
        return; // 正在测，忽略重复点击（按钮本来就是禁用的）

    m_closeRequested = false;
    m_log->clear();
    m_retestButton->setEnabled(false);
    m_closeButton->setEnabled(true);
    m_closeButton->setText(tr("取消"));
    setStatus(tr("正在测试连接…"), StatusKind::Info);

    m_tester = new SshConnectionTester(m_params);
    // 全部带上下文对象 this：工作线程发信号，不带上下文对象的话 lambda/槽会
    // 在工作线程上直接执行，碰 GUI 是未定义行为，见 sshworker.h 里的警告。
    connect(m_tester, &SshConnectionTester::logLine, this, &SshTestDialog::appendLine);
    connect(m_tester, &SshConnectionTester::hostKeyConfirmationNeeded, this, &SshTestDialog::confirmHostKey);
    connect(m_tester, &SshConnectionTester::keyboardInteractivePrompt, this,
            &SshTestDialog::promptKeyboardInteractive);
    connect(m_tester, &SshConnectionTester::testFinished, this, &SshTestDialog::showResult);
    // 线程对象没有父对象：弹窗先关掉的情况下它也要能自己收尾，不能在跑着的时候
    // 被 delete。finished 是 QThread 自己的信号，跟上面的 testFinished 不是一回事。
    connect(m_tester, &QThread::finished, m_tester, &QObject::deleteLater);
    m_tester->start();
}

void SshTestDialog::appendLine(const QString &text, SshConnectionTester::LineLevel level)
{
    QColor color = theme::text();
    switch (level) {
    case SshConnectionTester::LineLevel::Success:
        color = statusColor(StatusKind::Success);
        break;
    case SshConnectionTester::LineLevel::Warning:
        color = statusColor(StatusKind::Warning);
        break;
    case SshConnectionTester::LineLevel::Error:
        color = statusColor(StatusKind::Error);
        break;
    case SshConnectionTester::LineLevel::Info:
        break;
    }

    QTextCharFormat format;
    format.setForeground(color);
    QTextCursor cursor(m_log->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(text + QLatin1Char('\n'), format);
    m_log->setTextCursor(cursor);
    m_log->ensureCursorVisible();
}

void SshTestDialog::showResult(bool ok, bool cancelled, const QString &summary)
{
    // 结论本身已经由工作线程写进日志区了，横幅只做一眼可辨的归纳。
    m_tester = nullptr; // 线程已跑完；deleteLater 由 QThread::finished 那条连接负责

    // 落一份到应用日志：用户"测试通过、紧接着真连失败"这类反馈，光看弹窗
    // 和终端没法对齐时间点。
    qInfo().noquote() << "[sshtester]" << (cancelled ? "已取消" : (ok ? "成功" : "失败")) << summary;

    m_retestButton->setEnabled(true);
    m_closeButton->setText(tr("关闭"));
    m_closeButton->setEnabled(true);

    if (cancelled)
        setStatus(tr("测试已取消"), StatusKind::Warning);
    else if (ok)
        setStatus(tr("✓ 连接成功"), StatusKind::Success);
    else
        setStatus(tr("✗ 连接失败"), StatusKind::Error);

    if (m_closeRequested)
        QDialog::reject();
}

void SshTestDialog::reject()
{
    if (m_tester != nullptr) {
        // 不让直接关：工作线程可能还卡在 ssh_connect() 里，关掉弹窗之后它还会
        // 跑一阵子。先请它停下来，收到 testFinished 之后（见 showResult()）
        // 用户再点一次就能关了。
        m_closeRequested = true;
        m_tester->requestStop();
        setStatus(tr("正在取消…"), StatusKind::Warning);
        m_closeButton->setEnabled(false);
        return;
    }
    FramelessDialog::reject();
}

void SshTestDialog::confirmHostKey(SshConnectionTester::HostKeyStatus status, const QString &fingerprint)
{
    // 文案和取舍都跟正常连接（SshSession::confirmHostKey()）保持一致：指纹
    // 变化默认拒绝、不自动改写 known_hosts，只有首次连接才记下来。
    QString text;
    QMessageBox::StandardButton defaultButton = QMessageBox::No;
    switch (status) {
    case SshConnectionTester::HostKeyStatus::Unknown:
        text = tr("第一次连接这台主机，无法验证它的身份。\n\n指纹：%1\n\n要信任并继续吗？").arg(fingerprint);
        defaultButton = QMessageBox::Yes; // 首次连接是常规操作，默认可以继续
        break;
    case SshConnectionTester::HostKeyStatus::Changed:
        text = tr("⚠ 这台主机的指纹**变了**。\n\n新指纹：%1\n\n"
                  "这可能是服务器重装过，也可能是有人在中间冒充它。"
                  "不确定的话请先跟管理员核对指纹，不要继续。")
                   .arg(fingerprint);
        break;
    case SshConnectionTester::HostKeyStatus::Other:
        text = tr("这台主机换了一种密钥类型，本地记录的是另一种。\n\n指纹：%1\n\n"
                  "同样可能是中间人。要继续吗？")
                   .arg(fingerprint);
        break;
    default:
        text = tr("无法校验主机指纹。要继续吗？");
        break;
    }

    const auto reply = QMessageBox::question(this, tr("主机身份确认"), text, QMessageBox::Yes | QMessageBox::No,
                                              defaultButton);
    const bool accepted = reply == QMessageBox::Yes;
    if (m_tester != nullptr)
        m_tester->answerHostKey(accepted, accepted && status == SshConnectionTester::HostKeyStatus::Unknown);
}

void SshTestDialog::promptKeyboardInteractive(const QString &name, const QString &instruction,
                                               const QStringList &prompts, const QVector<int> &echoFlags)
{
    QStringList answers;
    const bool accepted = sshprompt::promptKeyboardInteractive(this, name, instruction, prompts, echoFlags, &answers);
    if (m_tester != nullptr)
        m_tester->answerKeyboardInteractive(accepted, accepted ? answers : QStringList());
}
