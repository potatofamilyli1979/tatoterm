#include "app/deployaidialog.h"

#include <QColor>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QPushButton>
#include <QVBoxLayout>

#include "ai/aiclient.h"
#include "core/credentialstore.h"
#include "core/deployai.h"
#include "style/theme.h"

namespace
{
QLabel *caption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                 .arg(theme::cssRgba(theme::textAlpha(65))));
    });
    return label;
}
} // namespace

DeployAiDialog::DeployAiDialog(CredentialStore *credentials, const QString &targetFacts, QWidget *parent)
    : FramelessDialog(parent), m_credentials(credentials), m_targetFacts(targetFacts)
{
    setWindowTitle(tr("AI 生成部署计划"));
    setFixedSize(780, 700);
    m_client = new AiClient(this);
    buildUi();
    refreshConfiguration();

    connect(m_client, &AiClient::delta, this, [this](const QString &text) {
        m_output->moveCursor(QTextCursor::End);
        m_output->insertPlainText(text);
        m_output->moveCursor(QTextCursor::End);
        m_status->setText(tr("生成中… 已收到 %1 字符").arg(m_output->toPlainText().size()));
    });
    connect(m_client, &AiClient::finished, this, &DeployAiDialog::onFinished);
    connect(m_client, &AiClient::failed, this, [this](const QString &message) {
        if (!m_streaming)
            return;
        m_streaming = false;
        m_generate->setEnabled(true);
        m_stop->setEnabled(false);
        m_status->setText(tr("生成失败：%1").arg(message));
    });
}

void DeployAiDialog::buildUi()
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *hint = caption(tr("描述你想部署什么，AI 只生成 JSON 计划；生成后先检查，再回部署面板"
                            "生成计划并二次确认执行。"),
                         this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    m_banner = new QLabel(this);
    m_banner->setWordWrap(true);
    m_banner->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(QColor(0xc0, 0x76, 0x5c).name()));
    auto *bannerRow = new QHBoxLayout;
    bannerRow->addWidget(m_banner, 1);
    m_settings = new QPushButton(tr("去设置"), this);
    theme::styleButton(m_settings, theme::ButtonVariant::Ghost);
    connect(m_settings, &QPushButton::clicked, this, [this]() {
        emit settingsRequested();
        reject();
    });
    bannerRow->addWidget(m_settings);
    layout->addLayout(bannerRow);

    layout->addWidget(caption(tr("目标机 facts（会一起发给 AI）"), this));
    m_facts = new QPlainTextEdit(this);
    m_facts->setReadOnly(true);
    m_facts->setFont(theme::monoFont(9));
    m_facts->setPlainText(m_targetFacts.isEmpty() ? tr("（还没有探测到目标机信息）") : m_targetFacts);
    m_facts->setMaximumHeight(82);
    layout->addWidget(m_facts);

    layout->addWidget(caption(tr("需求"), this));
    m_request = new QPlainTextEdit(this);
    m_request->setPlaceholderText(tr("例如：在选中的机器上装 nginx，写 /etc/nginx/conf.d/app.conf "
                                    "反代到 127.0.0.1:8080，然后启动并设置开机自启。"));
    m_request->setMaximumHeight(96);
    layout->addWidget(m_request);

    auto *actions = new QHBoxLayout;
    m_generate = new QPushButton(tr("生成计划"), this);
    theme::styleButton(m_generate, theme::ButtonVariant::Primary);
    m_stop = new QPushButton(tr("停止"), this);
    theme::styleButton(m_stop, theme::ButtonVariant::Ghost);
    m_stop->setEnabled(false);
    m_status = caption(tr("还没有生成"), this);
    connect(m_generate, &QPushButton::clicked, this, &DeployAiDialog::startGeneration);
    connect(m_stop, &QPushButton::clicked, this, &DeployAiDialog::stopGeneration);
    actions->addWidget(m_generate);
    actions->addWidget(m_stop);
    actions->addWidget(m_status, 1);
    layout->addLayout(actions);

    layout->addWidget(caption(tr("模型原始输出"), this));
    m_output = new QPlainTextEdit(this);
    m_output->setReadOnly(true);
    m_output->setFont(theme::monoFont(9));
    m_output->setPlaceholderText(tr("生成的 JSON 会显示在这里"));
    layout->addWidget(m_output, 1);

    auto *footer = new QHBoxLayout;
    m_use = new QPushButton(tr("使用这个计划"), this);
    theme::styleButton(m_use, theme::ButtonVariant::Primary);
    m_use->setEnabled(false);
    m_close = new QPushButton(tr("关闭"), this);
    theme::styleButton(m_close, theme::ButtonVariant::Ghost);
    connect(m_use, &QPushButton::clicked, this, &DeployAiDialog::usePlan);
    connect(m_close, &QPushButton::clicked, this, &DeployAiDialog::reject);
    footer->addWidget(m_use);
    footer->addStretch(1);
    footer->addWidget(m_close);
    layout->addLayout(footer);
}

void DeployAiDialog::refreshConfiguration()
{
    const AiConfig config = aiconfig::load(m_credentials);
    const bool configured = config.isComplete();
    m_banner->setText(configured
                          ? QString()
                          : tr("AI 助手还没配置：去 设置 › AI 助手 填接口地址、模型和 API key，"
                               "然后再回来生成。"));
    m_banner->setVisible(!configured);
    m_settings->setVisible(!configured);
    m_generate->setEnabled(configured && !m_streaming);
    if (!configured)
        m_status->setText(tr("未配置 AI 服务"));
}

void DeployAiDialog::startGeneration()
{
    if (m_streaming)
        return;
    const AiConfig config = aiconfig::load(m_credentials);
    if (!config.isComplete()) {
        refreshConfiguration();
        return;
    }
    const QString request = m_request->toPlainText().trimmed();
    if (request.isEmpty()) {
        m_status->setText(tr("先写一句需求。"));
        return;
    }

    m_output->clear();
    m_parsed = false;
    m_use->setEnabled(false);
    m_status->setText(tr("正在请求模型…"));
    m_generate->setEnabled(false);
    m_stop->setEnabled(true);
    m_streaming = true;

    QJsonArray messages;
    messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("system")},
                                {QStringLiteral("content"), deployAiSystemPrompt()}});
    messages.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                                {QStringLiteral("content"), deployAiUserPrompt(request, m_targetFacts)}});
    m_client->send(config, messages);
}

void DeployAiDialog::stopGeneration()
{
    if (!m_streaming)
        return;
    m_client->abort();
    m_streaming = false;
    m_generate->setEnabled(true);
    m_stop->setEnabled(false);
    m_status->setText(tr("已停止"));
}

void DeployAiDialog::onFinished()
{
    if (!m_streaming)
        return;
    m_streaming = false;
    m_generate->setEnabled(true);
    m_generate->setText(tr("重新生成"));
    m_stop->setEnabled(false);

    const DeployAiParseResult parsed = parseAiDeployPlan(m_output->toPlainText());
    if (!parsed.ok) {
        m_status->setText(parsed.error);
        return;
    }
    m_parsedPlan = parsed.plan;
    m_parsed = true;
    m_use->setEnabled(true);
    m_status->setText(tr("校验通过：%1（%2 步）。检查无误后点「使用这个计划」。")
                          .arg(parsed.plan.name)
                          .arg(parsed.plan.steps.size()));
}

void DeployAiDialog::usePlan()
{
    if (!m_parsed)
        return;
    m_acceptedPlan = m_parsedPlan;
    accept();
}

void DeployAiDialog::reject()
{
    if (m_streaming) {
        m_client->abort();
        m_streaming = false;
    }
    QDialog::reject();
}
