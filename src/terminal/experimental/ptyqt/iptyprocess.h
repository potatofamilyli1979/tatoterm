#ifndef IPTYPROCESS_H
#define IPTYPROCESS_H

#include <QString>
#include <QDebug>
#include <QThread> // Qt6 移植补丁：Qt5 下这个头文件靠别处间接 include 进来，Qt6 头文件瘦身之后不再传递，见 VENDORED.md

// 上游这里在 Q_OS_WIN 下 #include <QLocalSocket>，是给 WinPty 后端用的(它经
// 命名管道跟 winpty-agent 通信)。我们没拷 WinPty(见 VENDORED.md)，ConPTY 用
// 不到它；留着的话 ptyqt 就得为一个没人用的头文件额外链 Qt6::Network。

#define CONPTY_MINIMAL_WINDOWS_VERSION 18309

class IPtyProcess
{
public:
    enum PtyType
    {
        UnixPty = 0,
        WinPty = 1,
        ConPty = 2,
        AutoPty = 3
    };

    IPtyProcess()
        : m_pid(0)
        , m_trace(false)
    {  }
    virtual ~IPtyProcess() { }

    // workingDirectory 为空表示"用后端自己的默认值"（Unix 后端是用户家目录）。
    virtual bool startProcess(const QString &shellPath, QStringList environment, qint16 cols, qint16 rows,
                              const QString &workingDirectory = QString()) = 0;
    virtual bool resize(qint16 cols, qint16 rows) = 0;
    virtual bool kill() = 0;
    virtual PtyType type() = 0;
    virtual QString dumpDebugInfo() = 0;
    virtual QIODevice *notifier() = 0;
    virtual QByteArray readAll() = 0;
    virtual qint64 write(const QByteArray &byteArray) = 0;
    virtual bool isAvailable() = 0;
    virtual void moveToThread(QThread *targetThread) = 0;
    qint64 pid() { return m_pid; }
    QPair<qint16, qint16> size() { return m_size; }
    const QString lastError() { return m_lastError; }
    bool toggleTrace() { m_trace = !m_trace; return m_trace; }

protected:
    QString m_shellPath;
    QString m_lastError;
    qint64 m_pid;
    QPair<qint16, qint16> m_size; //cols / rows
    bool m_trace;
};

#endif // IPTYPROCESS_H
