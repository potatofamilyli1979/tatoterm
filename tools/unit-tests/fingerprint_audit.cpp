// 主机指纹审计（P2 安全）：指纹变化决策写入本地 SQLite，设置页能看到。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/fingerprint_audit.cpp /tmp/fingerprint_audit
//   QT_QPA_PLATFORM=offscreen /tmp/fingerprint_audit
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdio>

#include "core/truststore.h"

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
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    check(dir.isValid(), QStringLiteral("临时目录可用"));
    const QString dbPath = dir.filePath(QStringLiteral("trust.db"));

    {
        TrustStore store;
        check(store.open(dbPath), QStringLiteral("TrustStore 打开"), store.errorString());
        store.logFingerprintDecision(QStringLiteral("host-a"), 22, QStringLiteral("ssh"),
                                     QStringLiteral("SHA256:old-a"), QStringLiteral("SHA256:new-a"), false);
        store.logFingerprintDecision(QStringLiteral("host-b"), 2222, QStringLiteral("ssh"),
                                     QStringLiteral("SHA256:old-b"), QStringLiteral("SHA256:new-b"), true);
        const QVector<FingerprintAuditEntry> entries = store.listAuditLogEntries();
        check(entries.size() == 2, QStringLiteral("两条审计记录"), QString::number(entries.size()));
        bool foundA = false;
        bool foundB = false;
        for (const FingerprintAuditEntry &entry : entries) {
            if (entry.host == QStringLiteral("host-a") && entry.port == 22
                && entry.oldFingerprint == QStringLiteral("SHA256:old-a")
                && entry.newFingerprint == QStringLiteral("SHA256:new-a") && !entry.accepted) {
                foundA = true;
            }
            if (entry.host == QStringLiteral("host-b") && entry.port == 2222
                && entry.oldFingerprint == QStringLiteral("SHA256:old-b")
                && entry.newFingerprint == QStringLiteral("SHA256:new-b") && entry.accepted) {
                foundB = true;
            }
        }
        check(foundA, QStringLiteral("拒绝记录完整"));
        check(foundB, QStringLiteral("接受记录完整"));
    }

    // 重新打开：审计日志要落盘，不能只在内存里。
    {
        TrustStore store;
        check(store.open(dbPath), QStringLiteral("重新打开 TrustStore"), store.errorString());
        check(store.listAuditLogEntries().size() == 2, QStringLiteral("审计日志持久化"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
