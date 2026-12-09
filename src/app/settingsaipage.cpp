#include "app/settingsaipage.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include "ai/aiclient.h"
#include "app/settingswidgets.h"
#include "core/credentialstore.h"
#include "ssh/shellintegration.h"
#include "style/theme.h"

SettingsAiPage::SettingsAiPage(CredentialStore *credentials, QWidget *parent)
    : QWidget(parent), m_credentials(credentials)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace6());

    root->addWidget(settingswidgets::makeSectionHeading(this, tr("AI 助手")));

    auto *hint = new QLabel(tr("AI 助手使用你自己配置的 OpenAI 兼容服务，应用不内置任何服务商或 key。"
                               "三项没有填齐时，终端里的 AI 面板只显示“尚未配置”，不会发出任何请求。"),
                            this);
    hint->setWordWrap(true);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    root->addWidget(hint);

    auto *rows = new QVBoxLayout;
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);

    m_baseUrl = new QLineEdit(this);
    m_baseUrl->setPlaceholderText(QStringLiteral("https://api.deepseek.com/v1"));
    m_baseUrl->setClearButtonEnabled(true);
    rows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("接口地址"), tr("OpenAI 兼容的根地址，会在后面接 /chat/completions"), m_baseUrl));

    m_model = new QLineEdit(this);
    m_model->setPlaceholderText(QStringLiteral("deepseek-chat"));
    m_model->setClearButtonEnabled(true);
    auto *modelRow = settingswidgets::makeSettingsRow(this, tr("模型"), tr("由服务商提供，例如 deepseek-chat"), m_model);
    rows->addWidget(modelRow);

    m_apiKey = new QLineEdit(this);
    m_apiKey->setEchoMode(QLineEdit::Password);
    // 不设 placeholder：QLineEdit 在密码模式下会把 placeholder 也打成圆点，
    // 看起来像"已经保存了一个 key"，很容易误导。空着就是没配置。
    m_apiKey->setToolTip(tr("已保存的 key 以密码形式显示"));
    m_apiKey->setClearButtonEnabled(true);
    auto *keyRow = settingswidgets::makeSettingsRow(
        this, tr("API Key"), tr("保存在系统密钥链，不写入配置文件、不参与账号同步"), m_apiKey);
    rows->addWidget(keyRow);

    // Shell 集成：AI 判断"上一条命令失败"要靠远端上报退出码（OSC 133）。
    // 它会改动远端 shell 的 PROMPT_COMMAND，所以默认关、要在这一页显式打开，
    // 并且能查看到底往远端敲了什么。
    m_shellIntegration = new QCheckBox(this);
    m_shellIntegration->setChecked(shellintegration::enabled());
    connect(m_shellIntegration, &QCheckBox::toggled, this, [](bool checked) {
        shellintegration::setEnabled(checked);
    });
    m_viewScript = new QPushButton(tr("查看脚本"), this);
    theme::styleButton(m_viewScript, theme::ButtonVariant::Ghost);
    connect(m_viewScript, &QPushButton::clicked, this, [this]() {
        QMessageBox box(this);
        box.setWindowTitle(tr("Shell 集成要执行的命令"));
        box.setText(tr("启用后，新的 SSH 会话会在远端 shell 里执行下面这行（不写任何文件，"
                       "断开即失效；开头有空格，多数系统不会进 history）："));
        box.setDetailedText(shellintegration::promptCommandForDisplay());
        box.exec();
    });
    auto *shellRow = new QWidget(this);
    auto *shellLayout = new QHBoxLayout(shellRow);
    shellLayout->setContentsMargins(0, 0, 0, 0);
    shellLayout->addWidget(m_shellIntegration);
    shellLayout->addStretch(1);
    shellLayout->addWidget(m_viewScript);
    auto *shellSettingRow = settingswidgets::makeSettingsRow(
        this, tr("Shell 集成"),
#ifdef Q_OS_WIN
        // Windows 本地终端是 PowerShell/pwsh/cmd，注入的是 bash/zsh 语法，所以
        // 这一项在 Windows 上只对 SSH 会话生效（见 localterminalsession.cpp）。
        tr("SSH 会话上报工作目录和命令退出码（AI 助手判断命令失败用）。"
           "Windows 的本地终端是 PowerShell，不注入；下次打开会话生效，目前支持 bash / zsh"),
#else
        tr("本地终端与 SSH 会话上报工作目录和命令退出码（AI 助手判断命令失败用）。"
           "下次打开会话生效，目前支持 bash / zsh"),
#endif
        shellRow);
    settingswidgets::markLastRow(shellSettingRow);
    rows->addWidget(shellSettingRow);
    root->addLayout(rows);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    theme::styleDynamic(m_status, [this]() {
        m_status->setStyleSheet(
            QStringLiteral("color: %1; font-size: 12px;").arg(theme::cssRgba(theme::textAlpha(60))));
    });
    root->addWidget(m_status);
    root->addStretch(1);

    // 初值：地址/模型来自 QSettings，key 来自密钥链（loadSync，毫秒级）。
    const AiConfig config = aiconfig::load(m_credentials);
    m_baseUrl->setText(config.baseUrl);
    m_model->setText(config.model);
    m_apiKey->setText(config.apiKey);

    connect(m_baseUrl, &QLineEdit::editingFinished, this, &SettingsAiPage::saveEndpoint);
    connect(m_model, &QLineEdit::editingFinished, this, &SettingsAiPage::saveEndpoint);
    connect(m_apiKey, &QLineEdit::editingFinished, this, &SettingsAiPage::saveApiKey);
    connect(m_baseUrl, &QLineEdit::textChanged, this, [this]() { m_endpointDirty = true; });
    connect(m_model, &QLineEdit::textChanged, this, [this]() { m_endpointDirty = true; });
    connect(m_apiKey, &QLineEdit::textChanged, this, [this]() { m_keyDirty = true; });
}

void SettingsAiPage::saveEndpoint()
{
    AiConfig config;
    config.baseUrl = m_baseUrl->text();
    config.model = m_model->text();
    aiconfig::saveEndpoint(config);
    m_endpointDirty = false;
    setStatus(tr("已保存接口地址与模型。"));
}

void SettingsAiPage::saveApiKey()
{
    if (m_credentials == nullptr)
        return;
    const QString key = m_apiKey->text().trimmed();
    m_keyDirty = false;
    if (key.isEmpty()) {
        m_credentials->remove(aiconfig::apiKeyRef());
        setStatus(tr("已清除 API Key。"));
        return;
    }
    // 密钥链写入是异步 job；回调到达时设置窗口可能已经被关掉了，用
    // QPointer 守住，别对已析构的页面调 setStatus。
    QPointer<SettingsAiPage> guard(this);
    m_credentials->store(aiconfig::apiKeyRef(), key, [guard](bool ok, QString errorString) {
        if (guard == nullptr)
            return;
        if (ok)
            guard->setStatus(SettingsAiPage::tr("API Key 已保存到系统密钥链。"));
        else
            guard->setStatus(SettingsAiPage::tr("保存 API Key 失败：%1").arg(errorString), true);
    });
}

void SettingsAiPage::hideEvent(QHideEvent *event)
{
    if (m_endpointDirty)
        saveEndpoint();
    if (m_keyDirty)
        saveApiKey();
    QWidget::hideEvent(event);
}

void SettingsAiPage::setStatus(const QString &text, bool error)
{
    m_status->setText(text);
    // 直接设样式而不是 theme::styleDynamic：那个是"注册一次、主题变化时重跑"，
    // 挂在 setStatus 上会每保存一次就多注册一个回调。这条状态文字是瞬时的，
    // 主题切换时颜色不跟着变可以接受。
    m_status->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                .arg(theme::cssRgba(error ? theme::accent700() : theme::textAlpha(60))));
}
