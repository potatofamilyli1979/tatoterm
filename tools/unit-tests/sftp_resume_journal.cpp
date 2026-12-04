// SFTP 断点续传账本（P0-7(3)）：只有"我们记过的那次中断"才允许续传。
//
// 覆盖：空/损坏的账本、offset 取 max(partialBytes, targetSize) 再与源取小、
// 源 size/mtime/方向/路径任一变化即不可续、双方 mtime 都未知（0）算匹配、
// finish 清记录、跨实例持久化、写前重读保护别的进程写的记录、prune 的过期与
// "upload 的源已不存在"。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/sftp_resume_journal.cpp /tmp/sftp_resume_journal
//   QT_QPA_PLATFORM=offscreen /tmp/sftp_resume_journal
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "ssh/sftpresumejournal.h"

static int g_failures = 0;

static void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

static bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(bytes) == bytes.size();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir dir;
    check(dir.isValid(), QStringLiteral("临时目录可用"));
    const QString journalPath = dir.filePath(QStringLiteral("sftp-resume.json"));

    // ── 1. 不存在的账本 = 空账本，什么都不崩 ──
    {
        SftpResumeJournal journal(journalPath);
        check(!QFile::exists(journalPath), QStringLiteral("账本文件一开始不存在"));
        check(journal.records().isEmpty(), QStringLiteral("不存在的账本读出空表"));
        quint64 offset = 7;
        check(!journal.resumable(true, QStringLiteral("/tmp/a"), QStringLiteral("/tmp/b"), 100,
                                 1700000000, 0, &offset),
              QStringLiteral("没有记录时不可续"));
        check(offset == 7, QStringLiteral("不可续时不改 offset"));
        check(!SftpResumeJournal::defaultFilePath().isEmpty()
                  && SftpResumeJournal::defaultFilePath().endsWith(
                         QStringLiteral("/sftp-resume.json")),
              QStringLiteral("默认路径指向 sftp-resume.json"));
    }

    // ── 2. begin 之后的 offset 计算 ──
    const QString localPath = dir.filePath(QStringLiteral("local.bin"));
    const QString remotePath = QStringLiteral("/remote/local.bin");
    const quint64 sourceSize = 1000;
    const qint64 sourceMtime = 1700000000;
    {
        SftpResumeJournal journal(journalPath);
        journal.begin(true, localPath, remotePath, sourceSize, sourceMtime, 300, 1000);

        quint64 offset = 0;
        const bool partialResumable =
            journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime, 100, &offset);
        check(partialResumable && offset == 300,
              QStringLiteral("offset 取账本里的 partialBytes"),
              QStringLiteral("offset=%1").arg(offset));

        // 硬杀前最后几笔可能没记账：目标端比账本记的更大，那截同样是合法前缀。
        const bool targetResumable =
            journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime, 400, &offset);
        check(targetResumable && offset == 400,
              QStringLiteral("targetSize 更大时取 targetSize"),
              QStringLiteral("offset=%1").arg(offset));
        check(journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime, 400,
                                nullptr),
              QStringLiteral("offset 传 nullptr 也能判"));

        check(!journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime, sourceSize,
                                 &offset),
              QStringLiteral("targetSize 等于源大小 = 没有可续的字节"));
        check(!journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime, 2000,
                                 &offset),
              QStringLiteral("targetSize 超过源大小 = 不可续"));

        // 同键再 begin 是替换，不是追加。
        journal.begin(true, localPath, remotePath, sourceSize, sourceMtime, 500, 2000);
        check(journal.records().size() == 1, QStringLiteral("同键 begin 替换旧记录"),
              QStringLiteral("条数 %1").arg(journal.records().size()));
        check(journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime, 100,
                                &offset)
                  && offset == 500,
              QStringLiteral("替换后 offset 用新值"));
    }

    // ── 3. 源变了 / 方向变了 / 路径变了，都不可续 ──
    {
        SftpResumeJournal journal(journalPath);
        quint64 offset = 0;
        check(!journal.resumable(true, localPath, remotePath, sourceSize + 1, sourceMtime, 100,
                                 &offset),
              QStringLiteral("源 size 变了不可续"));
        check(!journal.resumable(true, localPath, remotePath, sourceSize, sourceMtime + 1, 100,
                                 &offset),
              QStringLiteral("源 mtime 变了不可续"));
        check(!journal.resumable(false, localPath, remotePath, sourceSize, sourceMtime, 100,
                                 &offset),
              QStringLiteral("方向不同不可续"));
        check(!journal.resumable(true, localPath + QStringLiteral(".other"), remotePath,
                                 sourceSize, sourceMtime, 100, &offset),
              QStringLiteral("本地路径不同不可续"));
        check(!journal.resumable(true, localPath, remotePath + QStringLiteral(".other"),
                                 sourceSize, sourceMtime, 100, &offset),
              QStringLiteral("远端路径不同不可续"));
    }

    // ── 4. 两边 mtime 都是 0（服务端不给 mtime）算匹配 ──
    {
        const QString remoteNoMtime = QStringLiteral("/remote/no-mtime.bin");
        SftpResumeJournal journal(journalPath);
        journal.begin(true, localPath, remoteNoMtime, 800, 0, 200, 3000);

        quint64 offset = 0;
        check(journal.resumable(true, localPath, remoteNoMtime, 800, 0, 0, &offset)
                  && offset == 200,
              QStringLiteral("双方 mtime 都为 0 算同一源"));
        check(!journal.resumable(true, localPath, remoteNoMtime, 800, 12345, 0, &offset),
              QStringLiteral("一边 mtime 未知、一边有值不算同一源"));
    }

    // ── 5. finish 之后记录消失、不可续 ──
    {
        const QString remotePersist = QStringLiteral("/remote/persist.bin");
        SftpResumeJournal journal(journalPath);
        journal.begin(false, localPath, remotePersist, 600, 1700000123, 100, 4000);
        check(journal.resumable(false, localPath, remotePersist, 600, 1700000123, 0, nullptr),
              QStringLiteral("下载记录可续"));

        journal.finish(false, localPath, remotePersist);
        check(!journal.resumable(false, localPath, remotePersist, 600, 1700000123, 0, nullptr),
              QStringLiteral("finish 后不可续"));
        bool found = false;
        for (const SftpResumeRecord &record : journal.records()) {
            if (record.remotePath == remotePersist)
                found = true;
        }
        check(!found, QStringLiteral("finish 后记录被删"));
        // 别的键（第 4 段那条）不受影响。
        check(journal.records().size() == 2, QStringLiteral("finish 只删自己那条"),
              QStringLiteral("条数 %1").arg(journal.records().size()));
        // 没记过的键 finish 是空操作，不该把别的记录写坏。
        journal.finish(true, QStringLiteral("/never"), QStringLiteral("/never"));
        check(journal.records().size() == 2, QStringLiteral("finish 未知键不增不减"));
    }

    // ── 6. 另一个实例能读到（持久化） ──
    {
        const QString remoteFresh = QStringLiteral("/remote/fresh.bin");
        SftpResumeJournal writer(journalPath);
        writer.begin(true, localPath, remoteFresh, 4096, 1700000200, 1024, 5000);

        SftpResumeJournal reader(journalPath);
        quint64 offset = 0;
        check(reader.resumable(true, localPath, remoteFresh, 4096, 1700000200, 0, &offset)
                  && offset == 1024,
              QStringLiteral("新实例读得到刚写的记录"));
        bool found = false;
        for (const SftpResumeRecord &record : reader.records()) {
            if (record.remotePath == remoteFresh) {
                found = record.sourceSize == 4096 && record.sourceMtimeSec == 1700000200
                        && record.partialBytes == 1024 && record.updatedAtMs == 5000
                        && record.upload;
            }
        }
        check(found, QStringLiteral("字段往返一致（size/mtime/partial/updatedAt/方向）"));
    }

    // ── 7. 两个实例各写一条，谁都不丢（写前重读合并） ──
    {
        const QString pathA = dir.filePath(QStringLiteral("two-a.json"));
        const QString remoteA = QStringLiteral("/remote/a.bin");
        const QString remoteB = QStringLiteral("/remote/b.bin");
        SftpResumeJournal a(pathA);
        SftpResumeJournal b(pathA);

        a.begin(true, localPath, remoteA, 1000, 1, 100, 10);
        b.begin(true, localPath, remoteB, 2000, 2, 200, 20);

        check(a.records().size() == 2, QStringLiteral("A 的实例能看到 B 的记录"),
              QStringLiteral("条数 %1").arg(a.records().size()));
        check(a.resumable(true, localPath, remoteB, 2000, 2, 0, nullptr),
              QStringLiteral("A 的实例能续 B 的记录"));
        SftpResumeJournal fresh(pathA);
        bool keptA = false;
        bool keptB = false;
        for (const SftpResumeRecord &record : fresh.records()) {
            if (record.remotePath == remoteA && record.partialBytes == 100)
                keptA = true;
            if (record.remotePath == remoteB && record.partialBytes == 200)
                keptB = true;
        }
        check(keptA && keptB, QStringLiteral("两条记录都落盘了（写前重读合并）"));
    }

    // ── 8. 损坏的 JSON = 空账本，之后还能正常写 ──
    {
        const QString brokenPath = dir.filePath(QStringLiteral("broken.json"));
        check(writeFile(brokenPath, QByteArrayLiteral("not json")),
              QStringLiteral("写入损坏内容"));
        const QString remoteAfterBroken = QStringLiteral("/remote/after-broken.bin");
        SftpResumeJournal journal(brokenPath);
        check(journal.records().isEmpty(), QStringLiteral("损坏 JSON 读出空表"));
        check(!journal.resumable(true, localPath, remoteAfterBroken, 100, 1, 0, nullptr),
              QStringLiteral("损坏 JSON 时不可续（不崩）"));

        journal.begin(true, localPath, remoteAfterBroken, 100, 1, 0, 30);
        quint64 offset = 0;
        check(journal.resumable(true, localPath, remoteAfterBroken, 100, 1, 0, &offset)
                  && offset == 0,
              QStringLiteral("坏账本之后 begin 能重新工作"));
        SftpResumeJournal fresh(brokenPath);
        check(fresh.records().size() == 1, QStringLiteral("损坏内容被覆盖成合法 JSON"));
    }

    // ── 9. prune：按时间清、upload 的源没了也清、download 不按本地文件判 ──
    {
        const QString prunePath = dir.filePath(QStringLiteral("prune.json"));
        const QString existingSource = dir.filePath(QStringLiteral("existing-src.bin"));
        const QString missingSource = dir.filePath(QStringLiteral("missing-src.bin"));
        check(writeFile(existingSource, QByteArrayLiteral("0123456789")),
              QStringLiteral("造一个存在的本地源文件"));

        const qint64 now = 1700000000000LL;
        const qint64 day = 24 * 60 * 60 * 1000LL;

        SftpResumeJournal journal(prunePath);
        const QString keepFresh = QStringLiteral("/remote/keep-fresh");
        const QString keepBoundary = QStringLiteral("/remote/keep-boundary");
        const QString oldUpload = QStringLiteral("/remote/old-upload");
        const QString missingUpload = QStringLiteral("/remote/missing-upload");
        const QString oldDownload = QStringLiteral("/remote/old-download");
        const QString keepDownload = QStringLiteral("/remote/keep-download");
        journal.begin(true, existingSource, keepFresh, 10, 1, 0, now - day);
        journal.begin(true, existingSource, oldUpload, 10, 1, 0, now - 40 * day);
        journal.begin(true, missingSource, missingUpload, 10, 1, 0, now - day);
        journal.begin(false, missingSource, oldDownload, 10, 1, 0, now - 40 * day);
        journal.begin(false, missingSource, keepDownload, 10, 1, 0, now - day);
        // 正好卡在 30 天边界上：不算"早于"，要保留。
        journal.begin(false, missingSource, keepBoundary, 10, 1, 0, now - 30 * day);
        check(journal.records().size() == 6, QStringLiteral("prune 前 6 条"));

        const int removed = journal.prune(30, now);
        check(removed == 3, QStringLiteral("prune 删掉 3 条"),
              QStringLiteral("实际 %1").arg(removed));

        SftpResumeJournal fresh(prunePath);
        const QVector<SftpResumeRecord> left = fresh.records();
        check(left.size() == 3, QStringLiteral("prune 后剩 3 条"),
              QStringLiteral("条数 %1").arg(left.size()));
        bool keptFreshOk = false;
        bool keptBoundaryOk = false;
        bool keptDownloadOk = false;
        bool staleGone = true;
        for (const SftpResumeRecord &record : left) {
            if (record.remotePath == keepFresh)
                keptFreshOk = true;
            else if (record.remotePath == keepBoundary)
                keptBoundaryOk = true;
            else if (record.remotePath == keepDownload)
                keptDownloadOk = true;
            if (record.remotePath == oldUpload || record.remotePath == missingUpload
                || record.remotePath == oldDownload)
                staleGone = false;
        }
        check(keptFreshOk, QStringLiteral("未过期的 upload 保留"));
        check(keptBoundaryOk, QStringLiteral("正好 30 天边界的记录保留"));
        check(keptDownloadOk,
              QStringLiteral("download 记录不因本地没有源文件被删"));
        check(staleGone, QStringLiteral("过期 / 源文件已不存在的记录都删干净"));
        check(journal.prune(30, now) == 0, QStringLiteral("没有可清的记录时返回 0"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
