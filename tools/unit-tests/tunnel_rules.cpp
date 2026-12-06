// 端口转发规则的持久化模型（P1-1 的底层）：protocol_options["tunnels"] 的
// JSON 往返、合法性判断、坏数据退化。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/tunnel_rules.cpp /tmp/tunnel_rules
//   QT_QPA_PLATFORM=offscreen /tmp/tunnel_rules
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

#include "core/tunnelrules.h"

static int g_failures = 0;
static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static TunnelRule makeLocal()
{
    TunnelRule rule;
    rule.type = TunnelType::Local;
    rule.listenPort = 3307;
    rule.targetHost = QStringLiteral("10.0.3.30");
    rule.targetPort = 3306;
    return rule;
}

static TunnelRule makeDynamic()
{
    TunnelRule rule;
    rule.type = TunnelType::Dynamic;
    rule.listenPort = 1080;
    return rule;
}

static TunnelRule makeRemote()
{
    TunnelRule rule;
    rule.type = TunnelType::Remote;
    rule.bindAddress = QStringLiteral("127.0.0.1");
    rule.listenPort = 9000;
    rule.targetHost = QStringLiteral("127.0.0.1");
    rule.targetPort = 3000;
    return rule;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    check(tunnelTypeCode(TunnelType::Local) == QStringLiteral("local"), QStringLiteral("local 编码"));
    check(tunnelTypeCode(TunnelType::Remote) == QStringLiteral("remote"), QStringLiteral("remote 编码"));
    check(tunnelTypeCode(TunnelType::Dynamic) == QStringLiteral("dynamic"), QStringLiteral("dynamic 编码"));
    check(tunnelTypeFromCode(QStringLiteral("remote")) == TunnelType::Remote, QStringLiteral("remote 解码"));
    check(tunnelTypeFromCode(QStringLiteral("dynamic")) == TunnelType::Dynamic, QStringLiteral("dynamic 解码"));
    check(tunnelTypeFromCode(QStringLiteral("garbage")) == TunnelType::Local,
          QStringLiteral("未知类型退回本地"));

    check(makeLocal().isValid(), QStringLiteral("本地规则合法"));
    check(makeDynamic().isValid(), QStringLiteral("SOCKS5 规则合法"));
    check(makeRemote().isValid(), QStringLiteral("远程规则合法"));

    {
        TunnelRule rule = makeLocal();
        rule.listenPort = 0;
        check(!rule.isValid(), QStringLiteral("本地规则缺监听端口不合法"));
        rule = makeLocal();
        rule.targetHost.clear();
        check(!rule.isValid(), QStringLiteral("本地规则缺目标主机不合法"));
        rule = makeLocal();
        rule.targetPort = 0;
        check(!rule.isValid(), QStringLiteral("本地规则缺目标端口不合法"));
        rule = makeDynamic();
        rule.listenPort = 0;
        check(!rule.isValid(), QStringLiteral("SOCKS5 缺监听端口不合法"));
        rule = makeRemote();
        rule.listenPort = 0;
        check(rule.isValid(), QStringLiteral("远程端口 0（服务端挑）合法"));
        rule = makeRemote();
        rule.targetHost.clear();
        check(!rule.isValid(), QStringLiteral("远程缺本机目标不合法"));
    }

    // 三种类型一起往返，可选字段不写进 JSON。
    {
        QJsonObject options;
        const QVector<TunnelRule> rules{makeLocal(), makeDynamic(), makeRemote()};
        setTunnelRulesInOptions(&options, rules);
        check(options.contains(QStringLiteral("tunnels")), QStringLiteral("写了 tunnels 键"));
        const QJsonArray array = options.value(QStringLiteral("tunnels")).toArray();
        check(array.size() == 3, QStringLiteral("三条规则都写进去了"), QString::number(array.size()));
        if (array.size() == 3) {
            const QJsonObject local = array.at(0).toObject();
            check(local.value(QStringLiteral("type")).toString() == QStringLiteral("local"),
                  QStringLiteral("第一条是 local"));
            check(local.value(QStringLiteral("listenPort")).toInt() == 3307, QStringLiteral("本地端口"));
            check(!local.contains(QStringLiteral("bindAddress")), QStringLiteral("本地规则不写 bindAddress"));
            const QJsonObject remote = array.at(2).toObject();
            check(remote.value(QStringLiteral("bindAddress")).toString() == QStringLiteral("127.0.0.1"),
                  QStringLiteral("远程规则带绑定地址"));
        }

        const QVector<TunnelRule> restored = tunnelRulesFromOptions(options);
        check(restored.size() == 3, QStringLiteral("读回三条"), QString::number(restored.size()));
        if (restored.size() == 3) {
            check(restored.at(0).type == TunnelType::Local
                      && restored.at(0).listenPort == 3307
                      && restored.at(0).targetHost == QStringLiteral("10.0.3.30")
                      && restored.at(0).targetPort == 3306,
                  QStringLiteral("本地字段往返一致"));
            check(restored.at(1).type == TunnelType::Dynamic && restored.at(1).listenPort == 1080,
                  QStringLiteral("SOCKS5 字段往返一致"));
            check(restored.at(2).type == TunnelType::Remote && restored.at(2).bindAddress == QStringLiteral("127.0.0.1")
                      && restored.at(2).listenPort == 9000 && restored.at(2).targetPort == 3000
                      && restored.at(2).targetHost == QStringLiteral("127.0.0.1"),
                  QStringLiteral("远程字段往返一致"));
        }
    }

    // 空列表要把整个键删掉，不留"有配置但一条都没有"的噪声。
    {
        QJsonObject options;
        setTunnelRulesInOptions(&options, {makeLocal()});
        setTunnelRulesInOptions(&options, {});
        check(!options.contains(QStringLiteral("tunnels")), QStringLiteral("空规则清掉 tunnels 键"));
    }

    // 坏数据 / 坏单条：整份配置当空，坏条目跳过，不能崩。
    {
        QJsonObject options;
        options.insert(QStringLiteral("tunnels"), QStringLiteral("not an array"));
        check(tunnelRulesFromOptions(options).isEmpty(), QStringLiteral("非数组当空"));

        QJsonArray array;
        array.append(QStringLiteral("junk"));
        array.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("local")}}); // 缺字段
        array.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("remote")},
                                 {QStringLiteral("listenPort"), 0},
                                 {QStringLiteral("targetHost"), QStringLiteral("127.0.0.1")},
                                 {QStringLiteral("targetPort"), 22}}); // 合法
        options.insert(QStringLiteral("tunnels"), array);
        const QVector<TunnelRule> rules = tunnelRulesFromOptions(options);
        check(rules.size() == 1, QStringLiteral("坏条目跳过，只剩合法的一条"), QString::number(rules.size()));
        if (rules.size() == 1)
            check(rules.at(0).type == TunnelType::Remote, QStringLiteral("剩下的是远程规则"));
    }

    // 非法规则保存时也不写进去。
    {
        QJsonObject options;
        TunnelRule bad;
        bad.type = TunnelType::Local; // 全空
        setTunnelRulesInOptions(&options, {bad});
        check(!options.contains(QStringLiteral("tunnels")), QStringLiteral("非法规则不落盘"));
    }

    // 描述文字至少把两端都写出来，给错误提示用。
    {
        const QString local = makeLocal().describe();
        check(local.contains(QStringLiteral("3307")) && local.contains(QStringLiteral("3306")),
              QStringLiteral("本地描述带两端端口"), local);
        const QString remote = makeRemote().describe();
        check(remote.contains(QStringLiteral("9000")) && remote.contains(QStringLiteral("3000")),
              QStringLiteral("远程描述带两端端口"), remote);
        const QString dynamic = makeDynamic().describe();
        check(dynamic.contains(QStringLiteral("1080")), QStringLiteral("SOCKS5 描述带端口"), dynamic);
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
