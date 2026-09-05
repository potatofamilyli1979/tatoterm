#pragma once

#include <QSqlDatabase>
#include <QString>

// 主机指纹信任存储 + 审计日志——交互规格"主机指纹变化"一条："阻断连接，
// 在会话区并列旧/新指纹，动作为「拒绝（默认）/接受并更新」，接受需再次
// 确认，且写入本地审计日志"。目前只有 RDP 接了这个(FreeRDP 的
// VerifyCertificateEx 回调正好区分"首次见到"和"证书变了"两种情况)；
// SPICE 走的是 spice-client-glib 的标准 TLS 验证(ca-file 预先配置好信任的
// CA，库自己按证书链验证，没有交互式回调可以接管)，没有对应的钩子可以
// 接这套 TOFU 流程；VNC 标准认证是纯密码，没有证书/指纹这个概念。三个
// 协议共用同一份存储，只是目前只有 RDP 真的会调用。
//
// 跟 ProfileStore 分开建独立的数据库文件(不是同一个 schema 里加两张表)，
// 是因为这是安全审计数据，关注点跟"连接配置"不是一回事，独立维护更清楚。
class TrustStore
{
public:
    TrustStore();
    ~TrustStore();

    bool open(const QString &dbPath = QString());
    QString errorString() const { return m_errorString; }

    // 查这个 host:port:protocol 有没有记录过的指纹——空字符串 = 从没见过
    // (TOFU：第一次连接直接信任、记下来，不用打扰用户；只有后续指纹跟
    // 记录的不一样才需要真正阻断确认，见交互规格原文)。
    QString findTrustedFingerprint(const QString &host, quint16 port, const QString &protocol) const;

    // 记下(或者用户选择接受更新后覆盖)这个 host 当前的指纹。
    void trustFingerprint(const QString &host, quint16 port, const QString &protocol, const QString &fingerprint);

    // 审计日志——每一次"检测到指纹变化"的事件都记一条，不管用户最后选的
    // 是接受还是拒绝。
    void logFingerprintDecision(const QString &host, quint16 port, const QString &protocol,
                                 const QString &oldFingerprint, const QString &newFingerprint, bool accepted);

private:
    bool ensureSchema();

    QSqlDatabase m_db;
    QString m_connectionName;
    mutable QString m_errorString;
};
