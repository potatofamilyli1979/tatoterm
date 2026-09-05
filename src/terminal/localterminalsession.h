#pragma once

#include "terminal/terminalsessionbase.h"

// 本地终端会话——TerminalSessionBase 起 $SHELL，工作目录是用户主目录。
class LocalTerminalSession : public TerminalSessionBase
{
    Q_OBJECT

public:
    explicit LocalTerminalSession(QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Local; }
};
