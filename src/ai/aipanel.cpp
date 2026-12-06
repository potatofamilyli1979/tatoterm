#include "ai/aipanel.h"

#include <QCheckBox>
#include <QEvent>
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include "ai/aiclient.h"
#include "ai/markdownrender.h"
#include "core/aitools.h"
#include "core/credentialstore.h"
#include "style/theme.h"

namespace
{
QString roleColor()
{
    return theme::cssRgba(theme::accent700());
}

QString mutedColor()
{
    return theme::cssRgba(theme::textAlpha(55));
}

// AI 回答里第一个 ``` 代码块的内容。没有就返回空——"插入命令"按钮据此
// 置灰，不给用户一个点了没反应的按钮。
QString firstCodeBlock(const QString &text)
{
    const int start = text.indexOf(QStringLiteral("```"));
    if (start < 0)
        return {};
    const int lineEnd = text.indexOf(QLatin1Char('\n'), start);
    if (lineEnd < 0)
        return {};
    const int end = text.indexOf(QStringLiteral("```"), lineEnd);
    if (end < 0)
        return {};
    return text.mid(lineEnd + 1, end - lineEnd - 1).trimmed();
}
} // namespace

AiPanel::AiPanel(CredentialStore *credentials, QWidget *parent) : QWidget(parent), m_credentials(credentials)
{
    setObjectName(QStringLiteral("AiPanel"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    layout->setSpacing(theme::kSpace2());

    auto *header = new QHBoxLayout;
    auto *title = new QLabel(tr("AI 助手"), this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    header->addWidget(title);
    m_modelLabel = new QLabel(this);
    m_modelLabel->setStyleSheet(QStringLiteral("font: 11px 'IBM Plex Mono'; color: %1;").arg(mutedColor()));
    header->addWidget(m_modelLabel);
    header->addStretch(1);
    m_clearButton = new QPushButton(tr("清空"), this);
    theme::styleButton(m_clearButton, theme::ButtonVariant::Ghost);
    header->addWidget(m_clearButton);
    layout->addLayout(header);

    // 未配置时的提示条：一条明确的"尚未配置 + 去设置"，而不是让用户对着
    // 一个发不出消息的输入框猜。
    m_banner = new QWidget(this);
    auto *bannerLayout = new QHBoxLayout(m_banner);
    bannerLayout->setContentsMargins(theme::kSpace2(), theme::kSpace2(), theme::kSpace2(), theme::kSpace2());
    m_bannerText = new QLabel(tr("尚未配置 AI 服务"), m_banner);
    m_bannerText->setToolTip(tr("需要填写接口地址、模型和 API Key，见 设置 › AI 助手"));
    m_bannerText->setWordWrap(true);
    bannerLayout->addWidget(m_bannerText, 1);
    m_settingsButton = new QPushButton(tr("去设置"), m_banner);
    theme::styleButton(m_settingsButton, theme::ButtonVariant::Secondary);
    bannerLayout->addWidget(m_settingsButton);
    m_banner->hide();
    layout->addWidget(m_banner);

    m_chat = new QTextBrowser(this);
    m_chat->setObjectName(QStringLiteral("AiChat"));
    m_chat->setReadOnly(true);
    m_chat->setAcceptRichText(true);
    m_chat->setFrameShape(QFrame::NoFrame);
    // 回答里的链接点了直接在系统浏览器打开，而不是在只读富文本里"跳转"。
    m_chat->setOpenExternalLinks(true);
    layout->addWidget(m_chat, 1);

    auto *contextRow = new QHBoxLayout;
    m_contextCheck = new QCheckBox(tr("附带终端上下文"), this);
    m_contextCheck->setChecked(true);
    m_contextCheck->setToolTip(tr("发送选中内容与最近终端输出；关闭则只发送你的问题"));
    contextRow->addWidget(m_contextCheck);
    contextRow->addStretch(1);
    m_copyButton = new QPushButton(tr("复制回答"), this);
    theme::styleButton(m_copyButton, theme::ButtonVariant::Ghost);
    m_insertButton = new QPushButton(tr("插入命令"), this);
    theme::styleButton(m_insertButton, theme::ButtonVariant::Ghost);
    m_insertButton->setToolTip(tr("把回答里第一条命令写进终端输入行（不执行）"));
    contextRow->addWidget(m_copyButton);
    contextRow->addWidget(m_insertButton);
    layout->addLayout(contextRow);

    m_input = new QPlainTextEdit(this);
    m_input->setPlaceholderText(tr("问点什么…（Ctrl+Enter 发送）"));
    m_input->setFixedHeight(72);
    layout->addWidget(m_input);

    auto *sendRow = new QHBoxLayout;
    sendRow->addStretch(1);
    m_stopButton = new QPushButton(tr("停止"), this);
    theme::styleButton(m_stopButton, theme::ButtonVariant::Secondary);
    m_stopButton->hide();
    m_sendButton = new QPushButton(tr("发送"), this);
    theme::styleButton(m_sendButton, theme::ButtonVariant::Primary);
    sendRow->addWidget(m_stopButton);
    sendRow->addWidget(m_sendButton);
    layout->addLayout(sendRow);

    // 流式输出每 80ms 最多重绘一次聊天区；逐字重绘整段 HTML 在长回答下会明显卡。
    m_renderTimer = new QTimer(this);
    m_renderTimer->setSingleShot(true);
    m_renderTimer->setInterval(80);
    connect(m_renderTimer, &QTimer::timeout, this, &AiPanel::renderChat);

    m_client = new AiClient(this);
    connect(m_client, &AiClient::delta, this, [this](const QString &delta) {
        if (m_streamingIndex < 0 || m_streamingIndex >= m_messages.size())
            return;
        m_messages[m_streamingIndex].text += delta;
        m_lastAnswer += delta;
        updateActions();
        scheduleRender();
    });
    connect(m_client, &AiClient::finished, this, [this]() {
        m_streaming = false;
        m_renderTimer->stop();
        const int index = m_streamingIndex;
        m_streamingIndex = -1;
        if (m_lastAnswer.trimmed().isEmpty()) {
            dropEmptyAssistant();
            appendMessage(Role::System, tr("AI 没有返回内容。"));
        } else if (m_toolRunner) {
            const std::optional<AiToolRequest> tool = parseAiToolRequest(m_lastAnswer);
            if (tool.has_value()) {
                // 把原始 ```tool JSON 换成一行说明，审批弹窗里再看完整命令。
                if (index >= 0 && index < m_messages.size())
                    m_messages[index].text = tr("请求执行只读工具：%1").arg(tool->name);
                m_lastAnswer.clear();
                renderChat();
                updateActions();
                m_sendButton->setEnabled(true);
                m_stopButton->hide();
                handleToolRequest(*tool);
                return;
            }
            renderChat();
        } else {
            renderChat();
        }
        m_sendButton->setEnabled(true);
        m_stopButton->hide();
        updateActions();
    });
    connect(m_client, &AiClient::failed, this, [this](const QString &message) {
        m_streaming = false;
        m_renderTimer->stop();
        m_streamingIndex = -1;
        dropEmptyAssistant();
        appendMessage(Role::Error, tr("请求失败：%1").arg(message));
        m_sendButton->setEnabled(true);
        m_stopButton->hide();
        updateActions();
    });

    connect(m_sendButton, &QPushButton::clicked, this, &AiPanel::send);
    connect(m_stopButton, &QPushButton::clicked, this, &AiPanel::stop);
    connect(m_settingsButton, &QPushButton::clicked, this, &AiPanel::settingsRequested);
    connect(m_clearButton, &QPushButton::clicked, this, [this]() {
        m_messages.clear();
        m_lastAnswer.clear();
        m_streamingIndex = -1;
        renderChat();
        updateActions();
    });
    connect(m_copyButton, &QPushButton::clicked, this, [this]() {
        if (!m_lastAnswer.isEmpty())
            QGuiApplication::clipboard()->setText(m_lastAnswer);
    });
    connect(m_insertButton, &QPushButton::clicked, this, [this]() {
        const QString command = firstCodeBlock(m_lastAnswer);
        if (!command.isEmpty())
            emit insertCommandRequested(command);
    });
    connect(m_input, &QPlainTextEdit::textChanged, this, &AiPanel::updateActions);

    // Ctrl+Enter / Ctrl+Return 发送；单独 Enter 是换行（可能是在写多行提示词）。
    auto *sendShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), m_input);
    auto *sendShortcut2 = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), m_input);
    connect(sendShortcut, &QShortcut::activated, this, &AiPanel::send);
    connect(sendShortcut2, &QShortcut::activated, this, &AiPanel::send);

    updateConfigurationBanner();
    updateActions();
}

void AiPanel::setContextProvider(std::function<QString()> provider)
{
    m_contextProvider = std::move(provider);
}

void AiPanel::setToolRunner(ToolRunner runner)
{
    m_toolRunner = std::move(runner);
}

QString AiPanel::systemPrompt() const
{
    QString prompt = tr("你是 TatoTerm 的内置运维助手，帮助用户排查 Linux、网络和服务配置问题。"
                        "回答用中文，简洁直接；需要用户自己执行命令时放进 ```bash 代码块，一次给一条可执行命令。"
                        "不要编造不存在的包名或参数；信息不足时先问清楚，不要猜目标环境。"
                        "上下文里的系统信息来自实际探测，可以信任。");
    // 只有真的能执行工具（SSH 会话注入了 runner）时才告诉模型工具协议；
    // 本地终端不诱导它发一个必然失败的请求。
    if (m_toolRunner)
        prompt += QStringLiteral("\n\n") + aiToolSystemPrompt();
    return prompt;
}

void AiPanel::focusInput()
{
    m_input->setFocus();
}

void AiPanel::prefillQuestion(const QString &question)
{
    m_input->setPlainText(question);
    m_input->setFocus();
    m_input->moveCursor(QTextCursor::End);
}

void AiPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 用户可能刚在设置里填完 key 回来——每次露出面板都重新判断一次配置。
    updateConfigurationBanner();
    if (!m_windowFilterInstalled && window() != nullptr) {
        window()->installEventFilter(this);
        m_windowFilterInstalled = true;
    }
}

bool AiPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == window() && event->type() == QEvent::WindowActivate)
        updateConfigurationBanner();
    return QWidget::eventFilter(watched, event);
}

void AiPanel::updateConfigurationBanner()
{
    const AiConfig config = aiconfig::load(m_credentials);
    const bool configured = config.isComplete();
    m_configured = configured;
    m_banner->setVisible(!configured);
    m_modelLabel->setText(config.model.isEmpty() ? tr("未配置") : config.model);
    m_input->setEnabled(configured);
    m_sendButton->setEnabled(configured);
    if (!configured)
        m_sendButton->setToolTip(tr("先在 设置 › AI 助手 里配置接口地址、模型和 API Key"));
    else
        m_sendButton->setToolTip(QString());
    updateActions();
}

void AiPanel::send()
{
    if (m_streaming)
        return;

    const AiConfig config = aiconfig::load(m_credentials);
    if (!config.isComplete()) {
        updateConfigurationBanner();
        appendSystem(tr("尚未配置 AI 服务，请先在 设置 › AI 助手 里填写。"), true);
        return;
    }

    const QString question = m_input->toPlainText().trimmed();
    if (question.isEmpty())
        return;

    const QString context = m_contextCheck->isChecked() ? buildContext() : QString();

    appendUser(question);
    m_input->clear();
    m_currentQuestion = question;
    m_toolRound = 0;
    QString content = question;
    if (!context.isEmpty())
        content = context + QStringLiteral("\n\n【用户问题】\n") + question;
    startRequest(content);
}

void AiPanel::startRequest(const QString &content)
{
    if (m_streaming)
        return;
    const AiConfig config = aiconfig::load(m_credentials);
    if (!config.isComplete()) {
        updateConfigurationBanner();
        appendSystem(tr("尚未配置 AI 服务，请先在 设置 › AI 助手 里填写。"), true);
        m_sendButton->setEnabled(true);
        return;
    }

    m_lastAnswer.clear();
    // 先把空的 AI 消息挂上去：流式的增量直接往这条里追加，角色标签只出现一次。
    m_messages.append({Role::Assistant, QString()});
    m_streamingIndex = m_messages.size() - 1;
    renderChat();
    updateActions();

    QJsonObject systemMessage;
    systemMessage.insert(QStringLiteral("role"), QStringLiteral("system"));
    systemMessage.insert(QStringLiteral("content"), systemPrompt());
    QJsonObject userMessage;
    userMessage.insert(QStringLiteral("role"), QStringLiteral("user"));
    userMessage.insert(QStringLiteral("content"), content);

    QJsonArray messages;
    messages.append(systemMessage);
    messages.append(userMessage);

    m_streaming = true;
    m_sendButton->setEnabled(false);
    m_stopButton->show();
    m_client->send(config, messages);
}

void AiPanel::handleToolRequest(const AiToolRequest &request)
{
    QString command;
    QString error;
    if (!aiToolCommand(request, &command, &error)) {
        appendMessage(Role::System, tr("工具参数不合法：%1").arg(error));
        sendToolContinuation(tr("工具 %1 的参数不合法：%2。请修正参数，或直接基于已有信息回答。")
                                 .arg(request.name, error));
        return;
    }

    QMessageBox box(QMessageBox::Question, tr("AI 工具审批"), QString(), QMessageBox::NoButton, this);
    box.setText(tr("AI 请求在目标机上执行只读工具：%1").arg(request.name));
    const QString reason = request.reason.trimmed().isEmpty() ? tr("（未说明）") : request.reason.trimmed();
    box.setInformativeText(tr("原因：%1\n\n将在目标机上执行：\n%2").arg(reason, command));
    box.setDetailedText(tr("工具参数：\n%1")
                            .arg(QString::fromUtf8(QJsonDocument(request.args).toJson(QJsonDocument::Indented))));
    auto *approve = box.addButton(tr("批准执行"), QMessageBox::AcceptRole);
    auto *deny = box.addButton(tr("拒绝"), QMessageBox::RejectRole);
    box.setDefaultButton(deny);
    box.exec();
    if (box.clickedButton() != approve) {
        appendMessage(Role::System, tr("已拒绝执行工具 %1。").arg(request.name));
        sendToolContinuation(tr("用户拒绝执行工具 %1。不要再次请求同一个工具；"
                                "请基于已有信息回答，或说明还缺少什么信息。")
                                 .arg(request.name));
        return;
    }

    if (!m_toolRunner) {
        appendMessage(Role::Error, tr("当前会话不支持执行工具。"));
        return;
    }
    m_toolBusy = true;
    m_sendButton->setEnabled(false);
    appendMessage(Role::System, tr("正在执行工具 %1…").arg(request.name));
    QPointer<AiPanel> self(this);
    const QString toolName = request.name;
    m_toolRunner(command, [self, toolName](bool ok, int exitCode, const QString &output) {
        if (!self)
            return;
        self->m_toolBusy = false;
        const QString result = aiToolResultText(toolName, ok, exitCode, output);
        self->appendMessage(Role::System, tr("工具结果：\n%1").arg(result.left(2000)));
        self->sendToolContinuation(result);
    });
}

void AiPanel::sendToolContinuation(const QString &toolResult)
{
    if (m_toolRound >= 4) {
        appendMessage(Role::Error, tr("工具调用轮数过多，已停止。请把问题拆小后再试。"));
        m_sendButton->setEnabled(true);
        return;
    }
    ++m_toolRound;
    appendMessage(Role::System, tr("把工具结果交回 AI 继续分析…"));
    const QString content =
        tr("【用户最初的问题】\n%1\n\n【工具结果】\n%2\n\n"
           "请基于工具结果继续回答。如果还需要工具，继续按 ```tool 格式一次请求一个；"
           "不需要就给出最终回答。")
            .arg(m_currentQuestion, toolResult);
    startRequest(content);
}


void AiPanel::stop()
{
    if (!m_streaming)
        return;
    m_client->abort();
    m_streaming = false;
    m_renderTimer->stop();
    m_streamingIndex = -1;
    dropEmptyAssistant();
    appendMessage(Role::System, tr("已停止。"));
    m_sendButton->setEnabled(true);
    m_stopButton->hide();
    updateActions();
}

QString AiPanel::buildContext() const
{
    if (!m_contextProvider)
        return {};
    QString context = m_contextProvider().trimmed();
    // 上下文别无限长：模型窗口有限，而且终端里可能滚着几万行日志。只留
    // 尾部 6000 字符（最近的输出最有诊断价值）。
    if (context.size() > 6000)
        context = context.right(6000);
    return context;
}

void AiPanel::appendSystem(const QString &text, bool error)
{
    appendMessage(error ? Role::Error : Role::System, text);
}

void AiPanel::appendUser(const QString &text)
{
    appendMessage(Role::User, text);
}

void AiPanel::appendMessage(Role role, const QString &text)
{
    m_messages.append({role, text});
    renderChat();
}

void AiPanel::scheduleRender()
{
    if (m_renderTimer != nullptr && !m_renderTimer->isActive())
        m_renderTimer->start();
}

void AiPanel::dropEmptyAssistant()
{
    if (!m_messages.isEmpty() && m_messages.last().role == Role::Assistant
        && m_messages.last().text.trimmed().isEmpty()) {
        m_messages.removeLast();
    }
}

void AiPanel::renderChat()
{
    if (m_chat == nullptr)
        return; // 构造过程中可能先收到 StyleChange
    markdownrender::Style style;
    style.text = theme::text();
    style.muted = theme::textAlpha(55);
    // 深色主题下 accent700 太暗，改用更亮的 accent400；判断依据是文字色的明度。
    const bool dark = theme::text().lightness() > 128;
    style.accent = dark ? theme::accent400() : theme::accent700();
    const QColor bg = theme::bg();
    const QColor fg = theme::text();
    const auto mix = [](int a, int b) { return (a * 92 + b * 8) / 100; };
    style.codeBackground = QColor(mix(bg.red(), fg.red()), mix(bg.green(), fg.green()), mix(bg.blue(), fg.blue()));
    style.codeBorder = style.accent;
    style.monoFamily = theme::monoFont(10).family();

    QScrollBar *bar = m_chat->verticalScrollBar();
    const bool atBottom = bar->value() >= bar->maximum() - 8;

    QString html = QStringLiteral("<html><body style=\"color:%1; font-size:13px;\">").arg(style.text.name());
    for (const Message &message : m_messages) {
        switch (message.role) {
        case Role::User:
        case Role::Assistant: {
            const QString label = message.role == Role::User ? tr("你") : tr("AI");
            html += QStringLiteral("<p style=\"margin:10px 0 2px; font-weight:600; color:%1;\">%2</p>")
                        .arg(style.accent.name(), label);
            html += markdownrender::toHtml(message.text, style);
            break;
        }
        case Role::System:
        case Role::Error: {
            const QString color = message.role == Role::Error ? QStringLiteral("#c0392b") : style.muted.name();
            QString text = message.text.toHtmlEscaped();
            text.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
            html += QStringLiteral("<p style=\"margin:6px 0; font-size:12px; color:%1;\">%2</p>")
                        .arg(color, text);
            break;
        }
        }
    }
    html += QStringLiteral("</body></html>");

    m_chat->setHtml(html);
    if (atBottom)
        bar->setValue(bar->maximum());
    else
        bar->setValue(qMin(bar->value(), bar->maximum()));
}

void AiPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)
        renderChat();
}

void AiPanel::updateActions()
{
    const bool hasAnswer = !m_lastAnswer.isEmpty();
    const bool hasCommand = hasAnswer && !firstCodeBlock(m_lastAnswer).isEmpty();
    m_insertButton->setEnabled(hasCommand);
    m_copyButton->setEnabled(hasAnswer);
    // 不要在这里重新读密钥链：updateActions() 挂在输入框 textChanged 上，
    // 每敲一个字都同步访问一次系统密钥链既慢又可能弹解锁框。配置状态由
    // updateConfigurationBanner() 缓存在 m_configured 里。
    m_sendButton->setEnabled(!m_streaming && m_configured && !m_input->toPlainText().trimmed().isEmpty());
}
