#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include "ssh/sshworker.h"

// 批量执行的目标：一个显示名 + 已经拼好的 SshWorker 参数（不再持有 profile，
// 调度器不需要知道连接是从哪来的）。
struct BatchTarget
{
    QString name;
    SshWorker::ConnectParams params;
    // 每台机器用不同的脚本（部署回滚要按各台的备份/原状态生成）；空 = 用
    // BatchRunner::start() 传的公共 command。
    QString commandOverride;
};

struct BatchResult
{
    enum class State { Pending, Running, Success, Failed, Timeout, Cancelled };

    QString name;
    State state = State::Pending;
    int exitCode = -1;
    QString stdoutText;
    QString stderrText;
    QString error;
    bool truncated = false;
    qint64 durationMs = 0;
};

// 多主机批量执行：同一批参数（命令、并发数、超时）跑到 N 个目标上，收集
// 退出码和输出。每台机器一个独立的 SshWorker（一次性 exec 模式），最多同时
// 跑 concurrency 个，其余排队。
//
// 全部逻辑在 GUI 线程；SshWorker 在自己的线程里做网络，结果通过信号回来。
// 界面（BatchRunDialog）只监听 resultUpdated/progress/finished。
class BatchRunner : public QObject
{
    Q_OBJECT

public:
    explicit BatchRunner(QObject *parent = nullptr);
    ~BatchRunner() override;

    bool isRunning() const { return m_running; }
    QVector<BatchResult> results() const { return m_results; }
    QString command() const { return m_command; }
    int concurrency() const { return m_concurrency; }
    int timeoutSeconds() const { return m_timeoutSeconds; }

    // 已经跑着的时候再调 start 会被忽略。
    void start(const QVector<BatchTarget> &targets, const QString &command, int concurrency,
               int timeoutSeconds);
    // 取消：正在跑的 requestStop，排队中的直接标记已取消。
    void cancel();

signals:
    void started();
    void resultUpdated(int index);
    void progress(int finished, int total);
    void finished();

private:
    struct Job
    {
        int index = -1;
        SshWorker *worker = nullptr;
        class QTimer *timeout = nullptr;
        bool settled = false;
        QString error;
    };

    void schedule();
    void finishJob(int index, BatchResult::State state, int exitCode, const QString &stdoutText,
                   const QString &stderrText, const QString &error, bool truncated, qint64 durationMs);
    void abandonWorker(Job *job);
    void cleanupWorkers();

    QVector<BatchTarget> m_targets;
    QVector<BatchResult> m_results;
    QVector<Job *> m_active;
    QString m_command;
    int m_concurrency = 4;
    int m_timeoutSeconds = 60;
    bool m_running = false;
    bool m_cancelled = false;
};
