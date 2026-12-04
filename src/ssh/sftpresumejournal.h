#pragma once

#include <QString>
#include <QVector>

// 断点账本里的一条：某一次（方向 + 本地路径 + 远端路径）的中断现场。
struct SftpResumeRecord
{
    bool upload = true;
    QString localPath;
    QString remotePath;
    quint64 sourceSize = 0;    // 源文件大小（upload=本地文件，download=远端文件）
    qint64 sourceMtimeSec = 0; // 源的 mtime，SFTP 只有秒精度；0 = 未知
    quint64 partialBytes = 0;  // 上次中断时目标端已经写好的字节数
    qint64 updatedAtMs = 0;
};

// SFTP 断点续传的账本：只承认"我们自己传了一半的那几次"，让下一次传输能接着传。
//
// 为什么非要这个账本：SFTP 没有事务，传输中断后目标端只留下前 N 个字节。**只凭
// "目标比源小"就续传是不安全的**——用户上传一个同名的新文件（比旧文件小）时，
// 远端旧文件的前半截会被误当成"已传部分"，拼出一个既不等于旧文件、也不等于新
// 文件的怪物，而且大小看起来还挺正常。所以续传只对账本里记录过的那次中断生效：
// 账本记下源文件的 size + mtime，只有源没被改动过，才承认目标端那截是同一个源
// 的合法前缀。
//
// 记录在传输**开始**时就写（partialBytes=0），而不是等失败时才写：硬杀、断电、
// 拔网线都不会给我们"写失败记录"的机会，但开始那一刻的 size + mtime 足以让下一
// 次判断"这还是不是同一个源"。传成功就把这条删掉。
//
// 存储是一个 JSON 文件（默认见 defaultFilePath()），键是「方向 + 本地路径 + 远端
// 路径」。路径用原样字符串精确比较，不做大小写、符号链接或路径规范化——调用方
// 负责传两端都稳定的绝对路径。
//
// 账本是纯缓存：文件不存在、打不开、JSON 坏了都当作空账本，**绝不能**让账本问题
// 挡住传输本身。线程边界：实例内部有可变缓存、没有加锁，调用方要保证同一个实例
// 只在同一个线程里用（SshWorker 是在工作线程里用的），不要跨线程共用。
class SftpResumeJournal
{
public:
    explicit SftpResumeJournal(const QString &filePath = QString());

    // 默认账本路径：AppDataLocation/sftp-resume.json，取不到 AppDataLocation
    // 时退回 ~/.tatoterm/sftp-resume.json。
    static QString defaultFilePath();

    // 方向/两端路径一致、源 size+mtime 没变、且还能续（offset < sourceSize）时
    // 返回 true。offset = min(sourceSize, max(partialBytes, targetSize))：
    // targetSize 是调用方 stat 目标端后传进来的——硬杀前最后几笔可能比账本
    // 记的更远，那部分同样是合法前缀。
    bool resumable(bool upload, const QString &localPath, const QString &remotePath,
                   quint64 sourceSize, qint64 sourceMtimeSec, quint64 targetSize,
                   quint64 *offset) const;

    // 开始/更新一次传输。同键记录被替换；不同键记录保留。
    void begin(bool upload, const QString &localPath, const QString &remotePath,
               quint64 sourceSize, qint64 sourceMtimeSec, quint64 partialBytes,
               qint64 nowMs);

    // 传输成功：删掉这个键的记录。
    void finish(bool upload, const QString &localPath, const QString &remotePath);

    // 清过期记录（updatedAtMs 早于 nowMs - maxAgeDays 天）以及源文件已不
    // 存在的 upload 记录（download 的源在远端，本地无法判断，只按时间清）。
    // 返回删掉的条数。
    int prune(int maxAgeDays, qint64 nowMs);

    QVector<SftpResumeRecord> records() const;

private:
    QString m_filePath;
    mutable QVector<SftpResumeRecord> m_records;
    mutable bool m_loaded = false;
    // 已经删掉、但还没写回磁盘的键（finish/prune 留下的）。save() 是"先重读
    // 再合并"的，不把删除意图单独记下来，合并时会把刚删的记录从磁盘那份里
    // 又读回来。
    mutable QVector<SftpResumeRecord> m_removed;
    void ensureLoaded() const;
    // 丢掉内存缓存，强制从磁盘重读（别的进程可能刚写过账本）。
    void reload() const;
    bool save() const;
};
