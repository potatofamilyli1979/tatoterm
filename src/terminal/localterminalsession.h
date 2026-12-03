#pragma once

#include "terminal/terminalsessionbase.h"

// 本地终端会话——TerminalSessionBase 起 $SHELL，工作目录是用户主目录。
class CredentialStore;

class LocalTerminalSession : public TerminalSessionBase
{
    Q_OBJECT

public:
    explicit LocalTerminalSession(CredentialStore *credentials, QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Local; }
};
