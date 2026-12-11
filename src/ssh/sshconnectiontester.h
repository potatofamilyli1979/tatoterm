#pragma once

#include <QString>
#include <QMutex>
#include <QThread>

#include <atomic>

#include <libssh/callbacks.h>

#include "core/proxyconfig.h"

struct ssh_session_struct;

// 「测试连接」用的连接器：拨号 / SSH 握手 / 主机指纹 / 认证 / 会话通道逐个
// 走一遍，每一步都通过 logLine() 报给界面，最后 testFinished() 给结论。
//
// **和 SshWorker 的区别：不建 pty、不启 shell、不碰 SFTP**，认证完开一个
// 空的 session channel 确认服务器允许开会话就断开——测试只回答"这些参数能
// 不能登上去"，不该在远端留下一个登录会话，也不该执行"登录后执行"里配的
// 命令（那条命令可能有副作用）。连接参数的拼法跟真连接保持一致（~/.ssh/config、
// 代理、跳板机的那一套都在），否则"测试通过、真连失败"才是最坏的结果。
//
// libssh 的 API 是阻塞的，所以和 SshWorker 一样跑在自己的线程里；取消通过
// requestStop()，但 ssh_connect() 本身要等它自己的超时(10 秒)才会回来。
class SshConnectionTester : public QThread
{
    Q_OBJECT

public:
    struct TestParams
    {
        QString host;
        quint16 port = 22;
        QString username;
        QString privateKeyPath; // 空 = 靠 agent / ~/.ssh 里的默认 key
        QString password;       // 空 = 不做密码认证
        // 跳板机，格式 [user@]host[:port]（用 sshJumpTarget() 拼）。与代理
        // 二选一，两个都填时以代理为准（跟 SshWorker 同样的取舍）。
        QString jumpHost;
        QString jumpPrivateKeyPath;
        QString jumpPassword;
        ProxyConfig proxy;
        QString proxyPassword;
    };

    // 日志行的级别，界面按这个上色。
    enum class LineLevel { Info, Success, Warning, Error };
    // 跟 SshWorker::HostKeyStatus 同一个语义，只是不把 sshworker.h 的依赖
    // 拖进这个类。
    enum class HostKeyStatus { Unknown, Changed, Other, Error };

    explicit SshConnectionTester(TestParams params, QObject *parent = nullptr);
    ~SshConnectionTester() override;

    void requestStop();
    // 主机指纹确认的回应——GUI 线程弹完确认框之后调这个把工作线程放行。
    // accepted=false 表示用户拒绝，测试中止。
    void answerHostKey(bool accepted, bool remember);
    // 键盘交互认证（TOTP/短信验证码）的应答；accepted=false 表示取消。
    void answerKeyboardInteractive(bool accepted, const QStringList &answers);

signals:
    // **接这些信号时必须传上下文对象**，理由见 sshworker.h 里同一条警告：
    // 省掉上下文对象的话 lambda 会跑在工作线程上。
    void logLine(QString text, SshConnectionTester::LineLevel level);
    void hostKeyConfirmationNeeded(SshConnectionTester::HostKeyStatus status, QString fingerprint);
    void keyboardInteractivePrompt(QString name, QString instruction, QStringList prompts,
                                   QVector<int> echoFlags);
    // cancelled=true 是用户中途取消，跟"参数不对连不上"要分开显示。
    void testFinished(bool ok, bool cancelled, QString summary);

protected:
    void run() override;

private:
    void log(const QString &text, LineLevel level = LineLevel::Info);
    bool connectSession(QString *error);
    bool verifyHostKey(QString *error);
    bool authenticate(QString *error);
    bool openSessionChannel(QString *error);
    void closeSession();

    // libssh 的跳板机回调（C 函数指针，userdata 传 this）。认证/指纹逻辑在
    // ssh/sshjumpauth.h，跟 SshWorker 共用，这里只做一层转发。
    static int jumpAuthenticate(ssh_session_struct *session, void *userdata);
    static int jumpVerifyKnownHost(ssh_session_struct *session, void *userdata);

    QString targetLabel() const;

    TestParams m_params;
    ssh_session_struct *m_session = nullptr;
    // libssh 只存指针不拷贝，所以必须活到连接结束，不能是局部变量。
    ssh_jump_callbacks_struct m_jumpCallbacks{};

    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_hostKeyAnswered{false};
    std::atomic<bool> m_hostKeyAccepted{false};
    std::atomic<bool> m_hostKeyRemember{false};
    QMutex m_kbdMutex;
    QStringList m_kbdAnswers;
    std::atomic<bool> m_kbdAnswered{false};
    std::atomic<bool> m_kbdAccepted{false};
};
