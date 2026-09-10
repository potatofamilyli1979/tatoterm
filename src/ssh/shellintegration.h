#pragma once

#include <QString>

// 「跟随 cd」需要远端 shell 主动上报工作目录（OSC 7 或 systemd 的 OSC 3008）。
// 很多服务器两个都不发：systemd 那个 profile 脚本是 256+ 才有的，而 bash 自己
// 从来不发 OSC 7。这里提供的是**由客户端往远端 shell 注入一行设置**的兜底办法
// ——VS Code 的 shell integration 是同一个思路。
//
// **这是会改动用户远端环境的操作，必须显式同意**，所以默认关闭，由
// QSettings 的 ssh/shellIntegration 控制，第一次启用时还要弹一次确认并把要发
// 的原文摊给用户看。不要改成默认开。
namespace shellintegration
{
// 会话建立后往远端 shell 敲的那一行。几个刻意的选择：
//
// - **开头有一个空格**：Debian/Ubuntu 的默认 HISTCONTROL 是 ignoreboth，
//   空格开头的命令不进 history。不能保证所有机器都这么配，但代价为零。
// - **prepend 而不是 append**：用户已有的 PROMPT_COMMAND 很可能以 `;` 结尾
//   （实测遇到过 `history -a;`），往后面接 `; __tato_cwd` 会拼出 `;;`，那是
//   bash 语法错误。放前面就没这个问题。
// - **认 zsh**：zsh 没有 PROMPT_COMMAND，用 precmd_functions。fish 语法完全
//   不同，会报一行错——设置项的说明里写清楚了。
// - **最后自己先调一次**：不用等到下一个提示符，面板立刻就能拿到当前目录。
inline QString promptCommandLine()
{
    return QStringLiteral(
        R"( __tato_cwd(){ printf '\033]7;file://%s%s\033\\' "${HOSTNAME:-localhost}" "$PWD"; }; )"
        R"(if [ -n "${ZSH_VERSION:-}" ]; then precmd_functions+=(__tato_cwd); )"
        R"(else case "${PROMPT_COMMAND:-}" in *__tato_cwd*) ;; )"
        R"(*) PROMPT_COMMAND="__tato_cwd${PROMPT_COMMAND:+; $PROMPT_COMMAND}";; esac; fi; __tato_cwd)"
        "\n");
}

// 给确认对话框用的、去掉尾部换行的可读形式。
inline QString promptCommandForDisplay()
{
    QString line = promptCommandLine();
    return line.trimmed();
}
} // namespace shellintegration
