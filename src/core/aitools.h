#pragma once

#include <QJsonObject>
#include <QString>
#include <optional>

// AI 工具调用（P1-8）：**不是让模型直接执行**，而是让它在回答里输出一个
// 受限的 ```tool JSON 块，TatoTerm 解析后逐条弹审批，批准了才在目标机上跑。
//
// 工具都是只读的：
//   read_file(path)          读目标机文本文件（最多 64KB）
//   check_service(name)      查 systemd 服务 active/enabled + status
//   run_diagnostic(command)  单条只读诊断命令（白名单 + 禁止管道/重定向/写操作）
struct AiToolRequest
{
    QString name;
    QJsonObject args;
    QString reason;
};

// 追加到 AI system prompt：告诉模型工具协议、可用工具和"一次一个"。
QString aiToolSystemPrompt();

// 从模型回复里找 ```tool / ```json 围栏或裸 JSON；找不到/不认识返回 nullopt。
std::optional<AiToolRequest> parseAiToolRequest(const QString &response, QString *error = nullptr);

// 把工具请求变成实际要执行的 shell 命令。参数不合法（路径不是绝对路径、
// 服务名怪、诊断命令不在只读白名单）时返回 false。
bool aiToolCommand(const AiToolRequest &request, QString *command, QString *error);

// 诊断命令是否只读：单条命令、无 ; & | > < ` $() 等，首命令在白名单内，
// 且 systemctl/journalctl/ip/mount/dmesg 的危险子命令被拒绝。
bool isReadOnlyDiagnostic(const QString &command);

// 给模型看的工具结果（长度截断，保留退出码）。
QString aiToolResultText(const QString &toolName, bool ok, int exitCode, const QString &output);
