#include "ai/aipanel.h"

#include <QCheckBox>
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QTextEdit>
#include <QVBoxLayout>

#include "ai/aiclient.h"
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

    m_chat = new QTextEdit(this);
    m_chat->setObjectName(QStringLiteral("AiChat"));
    m_chat->setReadOnly(true);
    m_chat->setAcceptRichText(true);
    m_chat->setFrameShape(QFrame::NoFrame);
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

    m_client = new AiClient(this);
    connect(m_client, &AiClient::delta, this, &AiPanel::appendAssistantText);
    connect(m_client, &AiClient::finished, this, [this]() {
        m_streaming = false;
        // 只给聊天区补空行，不要写进 m_lastAnswer——那份是"复制回答"的内容，
        // 尾部多两个换行复制出去很难看。
        if (!m_lastAnswer.isEmpty()) {
            m_chat->moveCursor(QTextCursor::End);
            m_chat->insertPlainText(QStringLiteral("\n\n"));
        }
        m_sendButton->setEnabled(true);
        m_stopButton->hide();
        updateActions();
        m_chat->verticalScrollBar()->setValue(m_chat->verticalScrollBar()->maximum());
    });
    connect(m_client, &AiClient::failed, this, [this](const QString &message) {
        m_streaming = false;
        appendSystem(tr("请求失败：%1").arg(message), true);
        m_sendButton->setEnabled(true);
        m_stopButton->hide();
        updateActions();
    });

    connect(m_sendButton, &QPushButton::clicked, this, &AiPanel::send);
    connect(m_stopButton, &QPushButton::clicked, this, &AiPanel::stop);
    connect(m_settingsButton, &QPushButton::clicked, this, &AiPanel::settingsRequested);
    connect(m_clearButton, &QPushButton::clicked, this, [this]() {
        m_chat->clear();
        m_lastAnswer.clear();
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
    m_lastAnswer.clear();
    updateActions();

    QJsonObject systemMessage;
    systemMessage.insert(QStringLiteral("role"), QStringLiteral("system"));
    systemMessage.insert(QStringLiteral("content"),
                         tr("你是 TatoTerm 的内置运维助手，帮助用户排查 Linux、网络和服务配置问题。"
                            "回答用中文，简洁直接；需要执行命令时放进 ```bash 代码块，一次给一条可执行命令。"
                            "不要编造不存在的包名或参数；信息不足时先问清楚，不要猜目标环境。"
                            "上下文里的系统信息来自实际探测，可以信任。"));

    QString content = question;
    if (!context.isEmpty())
        content = context + QStringLiteral("\n\n【用户问题】\n") + question;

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

void AiPanel::stop()
{
    if (!m_streaming)
        return;
    m_client->abort();
    m_streaming = false;
    appendSystem(tr("已停止。"));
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
    const QString color = error ? QStringLiteral("#b03030") : mutedColor();
    m_chat->moveCursor(QTextCursor::End);
    m_chat->insertHtml(QStringLiteral("<p style='color:%1;'>%2</p>")
                           .arg(color, text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
    m_chat->verticalScrollBar()->setValue(m_chat->verticalScrollBar()->maximum());
}

void AiPanel::appendUser(const QString &text)
{
    m_chat->moveCursor(QTextCursor::End);
    m_chat->insertHtml(QStringLiteral("<p><b style='color:%1;'>你</b></p>").arg(roleColor()));
    m_chat->insertPlainText(text);
    m_chat->insertPlainText(QStringLiteral("\n\n"));
    m_chat->verticalScrollBar()->setValue(m_chat->verticalScrollBar()->maximum());
}

void AiPanel::beginAssistant()
{
    m_chat->moveCursor(QTextCursor::End);
    m_chat->insertHtml(QStringLiteral("<p><b style='color:%1;'>AI</b></p>").arg(roleColor()));
}

void AiPanel::appendAssistantText(const QString &text)
{
    if (m_lastAnswer.isEmpty())
        beginAssistant();
    m_lastAnswer += text;
    m_chat->moveCursor(QTextCursor::End);
    m_chat->insertPlainText(text);
    m_chat->verticalScrollBar()->setValue(m_chat->verticalScrollBar()->maximum());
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
