#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

class QWidget;

// SSH keyboard-interactive（TOTP/短信/二次密码）的统一输入对话框。
// SshSession 和“测试连接”共用同一份实现，避免两边提示/密码框/取消行为不一致。
// 返回 true 表示用户确认，answers 与 prompts 一一对应；false 表示取消。
namespace sshprompt
{
bool promptKeyboardInteractive(QWidget *parent, const QString &name, const QString &instruction,
                               const QStringList &prompts, const QVector<int> &echoFlags,
                               QStringList *answers);
} // namespace sshprompt
