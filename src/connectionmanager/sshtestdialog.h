#pragma once

#include <QColor>
#include <QPointer>

#include "app/framelessdialog.h"
#include "ssh/sshconnectiontester.h"

class QLabel;
class QPushButton;
class QTextEdit;

// 「测试连接」弹窗：一边测一边把每一步（拨号 / SSH 握手 / 主机指纹 / 认证 /
// 会话通道）写进日志区，最后给一条成功或失败的结论。关掉弹窗就回到新建/编辑
// 连接的窗口，表单内容原样保留——填错了改完再点一次"测试连接"即可。
//
// 弹窗本身**不保存任何东西**，也不改 known_hosts；只有用户在指纹确认框里
// 接受首次连接时才会写入，跟正常连接的行为一致（见 SshSession::confirmHostKey()）。
class SshTestDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit SshTestDialog(SshConnectionTester::TestParams params, QWidget *parent = nullptr);
    ~SshTestDialog() override;

protected:
    // 测试还在跑时不直接关窗：先让工作线程停下来，等它回来再关（否则线程
    // 会在弹窗销毁之后继续跑）。
    void reject() override;

private:
    // 结果色的语义。具体 RGB 按当前深浅色主题算（见 statusColor()）——浅色底
    // 上用的是深一档的绿/红，深色底上用的是亮一档的，同一份值两头都读不清。
    enum class StatusKind { Info, Success, Warning, Error };

    void buildUi();
    void startTest();
    void appendLine(const QString &text, SshConnectionTester::LineLevel level);
    void setStatus(const QString &text, StatusKind kind);
    void applyStatusStyle();
    QColor statusColor(StatusKind kind) const;
    void showResult(bool ok, bool cancelled, const QString &summary);
    void confirmHostKey(SshConnectionTester::HostKeyStatus status, const QString &fingerprint);
    void promptKeyboardInteractive(const QString &name, const QString &instruction,
                                   const QStringList &prompts, const QVector<int> &echoFlags);

    SshConnectionTester::TestParams m_params;
    QPointer<SshConnectionTester> m_tester;
    QLabel *m_statusLabel = nullptr;
    StatusKind m_statusKind = StatusKind::Info;
    QTextEdit *m_log = nullptr;
    QPushButton *m_retestButton = nullptr;
    QPushButton *m_closeButton = nullptr;
    // 用户在测试跑着的时候点了关闭/取消：等工作线程停下来之后自动关窗，
    // 不需要再点第二次。
    bool m_closeRequested = false;
};
