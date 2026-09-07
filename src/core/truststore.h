#pragma once

#include <QSqlDatabase>
#include <QString>
#include <QVector>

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
// 设置页"主机指纹"表要展示的一行——直接对应 trusted_fingerprints 表的一条
// 记录，不需要更丰富的结构。
struct TrustedFingerprint
{
    QString host;
    quint16 port = 0;
    QString protocol;
    QString fingerprint;
};

// 设置页"安全与密钥链 · 打开审计日志"要展示的一行——直接对应
// fingerprint_audit_log 表的一条记录。
struct FingerprintAuditEntry
{
    qint64 createdAt = 0; // 秒级 epoch，见 logFingerprintDecision() 的写入方式
    QString host;
    quint16 port = 0;
    QString protocol;
    QString oldFingerprint;
    QString newFingerprint;
    bool accepted = false;
};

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

    // 设置页"安全与密钥链"用——列出全部已知主机指纹(按 host 排序)、删除单条。
    QVector<TrustedFingerprint> listTrustedFingerprints() const;
    bool deleteTrustedFingerprint(const QString &host, quint16 port, const QString &protocol);

    // 审计日志——每一次"检测到指纹变化"的事件都记一条，不管用户最后选的
    // 是接受还是拒绝。
    void logFingerprintDecision(const QString &host, quint16 port, const QString &protocol,
                                 const QString &oldFingerprint, const QString &newFingerprint, bool accepted);
    // 设置页"打开审计日志"用——按时间倒序列出全部记录，这张表只会随
    // 真实的指纹变化事件缓慢增长，不需要分页。
    QVector<FingerprintAuditEntry> listAuditLogEntries() const;

private:
    bool ensureSchema();

    QSqlDatabase m_db;
    QString m_connectionName;
    mutable QString m_errorString;
};
