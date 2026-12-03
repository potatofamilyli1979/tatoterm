#pragma once

#include <QSettings>
#include <QString>

// 客户端往用户的 shell（本地终端或远端 SSH 会话）注入一行设置，做两件事：
//   1. 每次提示符上报工作目录（OSC 7）——「跟随 cd」用；
//   2. 每条命令结束上报退出码（OSC 133 的 D 标记）——AI 助手判断"上一条命令
//      失败了"用。
// 很多 shell 两样都不发：systemd 的 OSC 3008 profile 脚本是 256+ 才有的，而
// bash 自己从来不发 OSC 7。VS Code 的 shell integration 是同一个思路。
// 本地终端与 SSH 用同一个开关（terminal/shellIntegration，旧键 ssh/shellIntegration
// 作为回退），注入内容完全一致。
//
// **这是会改动用户远端环境的操作，必须显式同意**，所以默认关闭，由
// QSettings 的 ssh/shellIntegration 控制，第一次启用时还要弹一次确认并把要发
// 的原文摊给用户看。不要改成默认开。
namespace shellintegration
{
// 这个开关现在同时管本地终端和 SSH——两边都是"往用户的 shell 里注入一行设置"。
// 旧版本只写 `ssh/shellIntegration`，读取时优先新键、回退旧键，升级后不用重开。
inline bool enabled()
{
    QSettings settings;
    if (settings.contains(QStringLiteral("terminal/shellIntegration")))
        return settings.value(QStringLiteral("terminal/shellIntegration")).toBool();
    return settings.value(QStringLiteral("ssh/shellIntegration"), false).toBool();
}

inline void setEnabled(bool on)
{
    QSettings settings;
    settings.setValue(QStringLiteral("terminal/shellIntegration"), on);
    settings.remove(QStringLiteral("ssh/shellIntegration"));
}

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
    // 两件事：
    //   1. OSC 7（工作目录）——「跟随 cd」用；
    //   2. OSC 133 的 D 标记——每条命令结束时把退出码报上来，AI 助手靠它
    //      判断"上一条命令失败了"。
    //
    // **不碰 PS1**：只改 PROMPT_COMMAND / precmd_functions（本来就要改，为了
    // 上报 cwd）。语义提示符协议里的 A/B/C 需要改 PS1 或上 DEBUG trap，前者
    // 容易把用户自定义的提示符弄坏、后者会跟 `set -x` 和函数调试打架；v1
    // 只要退出码，先不动它们。命令文本由 AI 上下文里的"最近终端输出"提供。
    //
    // 每处都有"已经加过就不再重复"的判断，重复执行无害。
    return QStringLiteral(
        R"( __tato_osc(){ printf '\033]%s\007' "$1"; }; )"
        R"(__tato_cwd(){ __tato_osc "7;file://${HOSTNAME:-localhost}$PWD"; }; )"
        R"(__tato_precmd(){ local __tato_e=$?; __tato_osc "133;D;$__tato_e"; __tato_cwd; }; )"
        R"(if [ -n "${ZSH_VERSION:-}" ]; then precmd_functions+=(__tato_precmd); )"
        R"(else case "${PROMPT_COMMAND:-}" in *__tato_precmd*) ;; *) PROMPT_COMMAND="__tato_precmd${PROMPT_COMMAND:+; $PROMPT_COMMAND}";; esac; fi; )"
        R"(__tato_cwd)"
        "\n");
}

// 给确认对话框用的、去掉尾部换行的可读形式。
inline QString promptCommandForDisplay()
{
    QString line = promptCommandLine();
    return line.trimmed();
}
} // namespace shellintegration
