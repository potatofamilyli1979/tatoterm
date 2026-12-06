#include "app/batchrunner.h"

#include <QDateTime>
#include <QTimer>

namespace
{
bool isTerminal(BatchResult::State state)
{
    return state != BatchResult::State::Pending && state != BatchResult::State::Running;
}
} // namespace

BatchRunner::BatchRunner(QObject *parent) : QObject(parent) {}

BatchRunner::~BatchRunner()
{
    cleanupWorkers();
}

void BatchRunner::cleanupWorkers()
{
    const QVector<Job *> jobs = m_active;
    m_active.clear();
    // 先全部 requestStop，再逐个 wait：串行 wait 时最后一个连接可能还在
    // ssh_connect() 里阻塞，没必要让前面已经停下的线程陪着等。
    for (Job *job : jobs) {
        if (job->timeout != nullptr) {
            job->timeout->stop();
            job->timeout->deleteLater();
        }
        if (job->worker != nullptr) {
            job->worker->disconnect(this);
            job->worker->requestStop();
        }
    }
    for (Job *job : jobs) {
        if (job->worker != nullptr) {
            if (!job->worker->wait(12000)) {
                // 连接卡在 ssh_connect() 时只能硬停；正常路径不会走到这里
                // （SSH_OPTIONS_TIMEOUT 是 10 秒）。
                job->worker->terminate();
                job->worker->wait(1000);
            }
            delete job->worker;
        }
        delete job;
    }
}

void BatchRunner::start(const QVector<BatchTarget> &targets, const QString &command, int concurrency,
                        int timeoutSeconds)
{
    if (m_running)
        return;
    cleanupWorkers();
    m_targets = targets;
    m_command = command;
    m_concurrency = qBound(1, concurrency, 8);
    m_timeoutSeconds = qBound(1, timeoutSeconds, 600);
    m_cancelled = false;
    m_results.clear();
    m_results.reserve(targets.size());
    for (const BatchTarget &target : targets) {
        BatchResult result;
        result.name = target.name;
        result.state = BatchResult::State::Pending;
        m_results.append(result);
    }
    m_running = true;
    emit started();
    emit progress(0, m_results.size());
    schedule();
}

void BatchRunner::cancel()
{
    if (!m_running)
        return;
    m_cancelled = true;
    m_running = false;
    int doneCount = 0;
    for (int i = 0; i < m_results.size(); ++i) {
        BatchResult &result = m_results[i];
        if (result.state == BatchResult::State::Pending || result.state == BatchResult::State::Running) {
            result.state = BatchResult::State::Cancelled;
            result.error = tr("已取消");
            emit resultUpdated(i);
        }
        if (isTerminal(result.state))
            ++doneCount;
    }
    for (Job *job : m_active) {
        if (job->settled)
            continue;
        job->settled = true;
        if (job->timeout != nullptr)
            job->timeout->stop();
        if (job->worker != nullptr)
            job->worker->requestStop();
    }
    emit progress(doneCount, m_results.size());
    emit finished();
}

void BatchRunner::schedule()
{
    if (!m_running)
        return;
    while (m_active.size() < m_concurrency) {
        int index = -1;
        for (int i = 0; i < m_results.size(); ++i) {
            if (m_results.at(i).state == BatchResult::State::Pending) {
                index = i;
                break;
            }
        }
        if (index < 0)
            return;

        auto *job = new Job;
        job->index = index;
        SshWorker::ConnectParams params = m_targets.at(index).params;
        const BatchTarget &target = m_targets.at(index);
        params.execCommand = target.commandOverride.isEmpty() ? m_command : target.commandOverride;
        // 批量场景不弹指纹确认；未知/变更的指纹直接失败（见 SshWorker）。
        params.rejectUnknownHostKey = true;
        params.loginCommand.clear();
        job->worker = new SshWorker(params);
        m_results[index].state = BatchResult::State::Running;
        emit resultUpdated(index);

        connect(job->worker, &SshWorker::commandFinished, this,
                [this, job](bool ok, int exitCode, const QString &out, const QString &err, const QString &error,
                            bool truncated, qint64 durationMs) {
                    if (job->settled || m_cancelled)
                        return;
                    job->settled = true;
                    finishJob(job->index, ok ? BatchResult::State::Success : BatchResult::State::Failed,
                              exitCode, out, err, error, truncated, durationMs);
                });
        connect(job->worker, &SshWorker::errorOccurred, this,
                [job](const QString &message) { job->error = message; });
        connect(job->worker, &SshWorker::disconnected, this, [this, job]() {
            if (job->settled || m_cancelled)
                return;
            job->settled = true;
            // 没有 commandFinished 就断了（认证失败、通道开不了等）。
            finishJob(job->index, BatchResult::State::Failed, -1, QString(), QString(),
                      job->error.isEmpty() ? tr("连接已断开") : job->error, false, 0);
        });
        connect(job->worker, &QThread::finished, this, [this, job]() {
            // 线程真正结束之后再回收，避免 QThread 还在跑就被删。
            m_active.removeAll(job);
            if (job->timeout != nullptr) {
                job->timeout->stop();
                job->timeout->deleteLater();
            }
            job->worker->deleteLater();
            delete job;
            schedule();
        });

        job->timeout = new QTimer(this);
        job->timeout->setSingleShot(true);
        job->timeout->setInterval(m_timeoutSeconds * 1000);
        connect(job->timeout, &QTimer::timeout, this, [this, job]() {
            if (job->settled || m_cancelled)
                return;
            job->settled = true;
            finishJob(job->index, BatchResult::State::Timeout, -1, QString(), QString(),
                      tr("超过 %1 秒没有结束").arg(m_timeoutSeconds), false, m_timeoutSeconds * 1000LL);
            job->worker->requestStop();
        });

        m_active.append(job);
        job->worker->start();
        job->timeout->start();
    }
}

void BatchRunner::finishJob(int index, BatchResult::State state, int exitCode, const QString &stdoutText,
                            const QString &stderrText, const QString &error, bool truncated, qint64 durationMs)
{
    if (index < 0 || index >= m_results.size())
        return;
    BatchResult &result = m_results[index];
    if (isTerminal(result.state))
        return;
    result.state = state;
    result.exitCode = exitCode;
    result.stdoutText = stdoutText;
    result.stderrText = stderrText;
    result.error = error;
    result.truncated = truncated;
    result.durationMs = durationMs;
    emit resultUpdated(index);

    // 标记完这一台，看看整批是不是都到终态了。
    int doneCount = 0;
    for (const BatchResult &item : m_results) {
        if (isTerminal(item.state))
            ++doneCount;
    }
    emit progress(doneCount, m_results.size());
    if (doneCount == m_results.size() && m_running) {
        m_running = false;
        emit finished();
    }
}
