// AI 工具调用（P1-8）的协议解析与只读安全门。
//
// 模型只能"提议"工具；TatoTerm 解析 ```tool JSON，再走审批。这里测：
//   - 围栏/裸 JSON/前后带说明的解析；
//   - read_file/check_service/run_diagnostic 的参数校验与命令生成；
//   - 诊断命令白名单：只读单条放行，管道/重定向/串联/写服务/清日志等拒绝。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/ai_tools.cpp /tmp/ai_tools
//   QT_QPA_PLATFORM=offscreen /tmp/ai_tools
#include <QCoreApplication>
#include <cstdio>

#include "core/aitools.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

QString commandFor(const QString &name, const QJsonObject &args)
{
    AiToolRequest request;
    request.name = name;
    request.args = args;
    QString command;
    QString error;
    if (!aiToolCommand(request, &command, &error))
        return QStringLiteral("<拒绝：%1>").arg(error);
    return command;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // ── 解析 ──
    {
        const QString tool = QStringLiteral(
            "我需要确认发行版。\n```tool\n"
            "{\"tool\":\"read_file\",\"args\":{\"path\":\"/etc/os-release\"},\"reason\":\"确认发行版\"}\n"
            "```\n");
        QString error;
        const auto parsed = parseAiToolRequest(tool, &error);
        check(parsed.has_value() && parsed->name == QStringLiteral("read_file")
                  && parsed->args.value(QStringLiteral("path")).toString() == QStringLiteral("/etc/os-release")
                  && parsed->reason == QStringLiteral("确认发行版"),
              QStringLiteral("```tool 围栏解析"), error);

        const auto jsonFence = parseAiToolRequest(
            QStringLiteral("```json\n{\"tool\":\"check_service\",\"args\":{\"name\":\"nginx\"}}\n```"));
        check(jsonFence.has_value() && jsonFence->name == QStringLiteral("check_service"),
              QStringLiteral("```json 围栏解析"));

        const auto bare = parseAiToolRequest(
            QStringLiteral("{\"tool\":\"run_diagnostic\",\"args\":{\"command\":\"df -h\"}}"));
        check(bare.has_value() && bare->name == QStringLiteral("run_diagnostic"),
              QStringLiteral("裸 JSON 解析"));

        const auto unknown = parseAiToolRequest(QStringLiteral("{\"tool\":\"rm_rf\",\"args\":{}}"), &error);
        check(!unknown.has_value(), QStringLiteral("未知工具被拒绝"), error);

        const auto prose = parseAiToolRequest(QStringLiteral("这是普通回答，没有工具。"));
        check(!prose.has_value(), QStringLiteral("普通回答不误判"));
    }

    // ── 命令生成 ──
    {
        const QString read = commandFor(QStringLiteral("read_file"),
                                        {{QStringLiteral("path"), QStringLiteral("/etc/os-release")}});
        check(read.contains(QStringLiteral("head -c 65536"))
                  && read.contains(QStringLiteral("/etc/os-release")),
              QStringLiteral("read_file 生成 head（带 64KB 上限）"), read);
        check(commandFor(QStringLiteral("read_file"),
                         {{QStringLiteral("path"), QStringLiteral("etc/passwd")}})
                  .startsWith(QStringLiteral("<拒绝")),
              QStringLiteral("read_file 拒绝相对路径"));
        check(commandFor(QStringLiteral("read_file"),
                         {{QStringLiteral("path"), QStringLiteral("/etc/it's.conf")}})
                  .contains(QStringLiteral("'\\''")),
              QStringLiteral("read_file 路径里的单引号被转义"));

        const QString svc = commandFor(QStringLiteral("check_service"),
                                       {{QStringLiteral("name"), QStringLiteral("nginx")}});
        check(svc.contains(QStringLiteral("is-active")) && svc.contains(QStringLiteral("is-enabled")),
              QStringLiteral("check_service 查 active/enabled/status"), svc);
        check(commandFor(QStringLiteral("check_service"),
                         {{QStringLiteral("name"), QStringLiteral("nginx; reboot")}})
                  .startsWith(QStringLiteral("<拒绝")),
              QStringLiteral("check_service 拒绝注入"));

        check(commandFor(QStringLiteral("run_diagnostic"),
                         {{QStringLiteral("command"), QStringLiteral("df -h")}})
                  == QStringLiteral("df -h"),
              QStringLiteral("诊断命令放行 df"));
    }

    // ── 只读白名单 ──
    {
        check(isReadOnlyDiagnostic(QStringLiteral("uptime")), QStringLiteral("uptime 只读"));
        check(isReadOnlyDiagnostic(QStringLiteral("systemctl status nginx")),
              QStringLiteral("systemctl status 只读"));
        check(isReadOnlyDiagnostic(QStringLiteral("journalctl -u nginx -n 50 --no-pager")),
              QStringLiteral("journalctl 只读"));
        check(isReadOnlyDiagnostic(QStringLiteral("df -h")), QStringLiteral("df -h 只读"));
        check(isReadOnlyDiagnostic(QStringLiteral("ps aux")), QStringLiteral("ps aux 只读"));
        check(!isReadOnlyDiagnostic(QStringLiteral("systemctl restart nginx")),
              QStringLiteral("拒绝 restart"));
        check(!isReadOnlyDiagnostic(QStringLiteral("rm -rf /")), QStringLiteral("拒绝 rm"));
        check(!isReadOnlyDiagnostic(QStringLiteral("df -h | tee /tmp/x")),
              QStringLiteral("拒绝管道"));
        check(!isReadOnlyDiagnostic(QStringLiteral("cat /etc/passwd; id")),
              QStringLiteral("拒绝串联"));
        check(!isReadOnlyDiagnostic(QStringLiteral("echo $(reboot)")),
              QStringLiteral("拒绝命令替换"));
        check(!isReadOnlyDiagnostic(QStringLiteral("journalctl --vacuum-time=1d")),
              QStringLiteral("拒绝清日志"));
        check(!isReadOnlyDiagnostic(QStringLiteral("ip link set eth0 down")),
              QStringLiteral("拒绝改网络"));
        check(!isReadOnlyDiagnostic(QStringLiteral("dmesg -C")), QStringLiteral("拒绝清 dmesg"));
        check(!isReadOnlyDiagnostic(QStringLiteral("apt-get install nginx")),
              QStringLiteral("拒绝装包"));
        check(!isReadOnlyDiagnostic(QStringLiteral("ifconfig eth0 down")),
              QStringLiteral("拒绝 ifconfig 改网络"));
        check(!isReadOnlyDiagnostic(QStringLiteral("tail -f /var/log/syslog")),
              QStringLiteral("拒绝 tail -f 跟读"));
        check(!isReadOnlyDiagnostic(QStringLiteral("ping -f 127.0.0.1")),
              QStringLiteral("拒绝 ping flood"));
    }

    // ── 结果格式 / 截断 ──
    {
        const QString result = aiToolResultText(QStringLiteral("df"),
                                                true, 0, QStringLiteral("Filesystem\n/dev 10%"));
        check(result.contains(QStringLiteral("退出码 0")) && result.contains(QStringLiteral("Filesystem")),
              QStringLiteral("结果带退出码和输出"), result);
        const QString huge = aiToolResultText(QStringLiteral("cat"), true, 0, QString(20000, QLatin1Char('x')));
        check(huge.contains(QStringLiteral("输出过长，已截断")), QStringLiteral("超长输出截断"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
