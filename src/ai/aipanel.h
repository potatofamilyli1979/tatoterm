#pragma once

#include <functional>

#include <QVector>
#include <QWidget>

class AiClient;
struct AiToolRequest;
class CredentialStore;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;
class QTimer;

// 终端里的 AI 助手面板——跟「远程文件」共用右侧抽屉（SSH 下是两个页签）。
//
// 交互原则（产品决定）：
//   ● 用户自己配服务商/模型/key，没配就只显示"尚未配置 + 去设置"，不发请求；
//   ● **只建议、不执行**：回答里的命令可以"插入终端"（写进输入行、不回车）；
//   ● 上下文默认带，但可以关；发送前能看到"会带什么"的说明；
//   ● 一次只跑一个请求，有"停止"。
class AiPanel : public QWidget
{
    Q_OBJECT

public:
    explicit AiPanel(CredentialStore *credentials, QWidget *parent = nullptr);

    using ToolDone = std::function<void(bool ok, int exitCode, const QString &output)>;
    using ToolRunner = std::function<bool(const QString &command, ToolDone done)>;
    // 由会话注入：SSH 会为本会话新开一条 exec 连接执行工具；本地终端不支持。
    void setToolRunner(ToolRunner runner);

    // 返回"目标环境 + 最近输出 + 选中内容"的上下文文本；由会话层提供
    // （SSH 会带上探测到的发行版信息）。
    void setContextProvider(std::function<QString()> provider);
    void focusInput();
    // 把问题预填进输入框（不发送）——终端右键"让 AI 解释选中内容"用它，
    // 用户确认后再按 Ctrl+Enter。
    void prefillQuestion(const QString &question);

signals:
    // 用户点了"去设置"——SessionWindow 打开设置窗口的 AI 页。
    void settingsRequested();
    // 用户点了"插入命令"：命令写进终端输入行，不执行。
    void insertCommandRequested(const QString &command);

protected:
    void showEvent(QShowEvent *event) override;
    // 深浅色切换时聊天区的 HTML 颜色是烘进去的，要整段重绘一次。
    void changeEvent(QEvent *event) override;
    // 监听顶层窗口重新激活：用户在设置里填完 key 关掉设置窗口回来时，
    // 面板可能一直露着、不会触发 showEvent，需要在这里重新读一次配置。
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void send();
    void stop();
    void updateConfigurationBanner();
    void startRequest(const QString &content);
    void handleToolRequest(const AiToolRequest &request);
    void sendToolContinuation(const QString &toolResult);
    QString systemPrompt() const;
    enum class Role { User, Assistant, System, Error };
    struct Message
    {
        Role role = Role::System;
        QString text;
    };

    void appendSystem(const QString &text, bool error = false);
    void appendUser(const QString &text);
    void appendMessage(Role role, const QString &text);
    // 流式输出时每来一小段就重建整段 HTML 太费；攒 80ms 重绘一次。
    void scheduleRender();
    void renderChat();
    // 流式请求没产出任何内容就结束/失败时，把那条空的 AI 消息去掉，
    // 免得聊天区剩一个孤零零的角色标签。
    void dropEmptyAssistant();
    void updateActions();
    QString buildContext() const;

    CredentialStore *m_credentials = nullptr;
    std::function<QString()> m_contextProvider;

    AiClient *m_client = nullptr;
    QTextBrowser *m_chat = nullptr;
    QPlainTextEdit *m_input = nullptr;
    QPushButton *m_sendButton = nullptr;
    QPushButton *m_stopButton = nullptr;
    QPushButton *m_insertButton = nullptr;
    QPushButton *m_copyButton = nullptr;
    QPushButton *m_clearButton = nullptr;
    QPushButton *m_settingsButton = nullptr;
    QCheckBox *m_contextCheck = nullptr;
    QLabel *m_modelLabel = nullptr;
    QWidget *m_banner = nullptr;
    QLabel *m_bannerText = nullptr;

    QVector<Message> m_messages;
    QTimer *m_renderTimer = nullptr;
    QString m_lastAnswer;
    // 正在流式写入的那条 assistant 消息在 m_messages 里的下标；-1 = 没有。
    int m_streamingIndex = -1;
    bool m_streaming = false;
    ToolRunner m_toolRunner;
    QString m_currentQuestion;
    int m_toolRound = 0;
    bool m_toolBusy = false;
    bool m_configured = false;
    bool m_windowFilterInstalled = false;
};
