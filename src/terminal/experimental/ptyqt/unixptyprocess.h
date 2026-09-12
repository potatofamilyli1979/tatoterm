#ifndef UNIXPTYPROCESS_H
#define UNIXPTYPROCESS_H

#include "iptyprocess.h"
#include <QProcess>
#include <QSocketNotifier>


// support for build with MUSL on Alpine Linux
#ifndef _PATH_UTMPX
#include <sys/time.h>
# define _PATH_UTMPX	"/var/log/utmp"
#endif

class ShellProcess : public QProcess
{
    friend class UnixPtyProcess;
    Q_OBJECT
public:
    ShellProcess( )
        : QProcess( )
        , m_handleMaster(-1)
        , m_handleSlave(-1)
    {
        setProcessChannelMode(QProcess::SeparateChannels);
        // Qt6 移植补丁：QProcess::setupChildProcess() 虚函数在 Qt 6.6 起被废弃
        // (改成故意返回一个没法用的哨兵类型逼你迁移)，替代方案是
        // setChildProcessModifier(std::function<void()>)，效果一样(fork 出来的
        // 子进程执行 exec 之前跑这段代码)，只是从"重写虚函数"变成"传一个
        // 回调"，见 VENDORED.md。原来的 doSetupChildProcess() 函数体完全不用改。
        setChildProcessModifier([this]() { doSetupChildProcess(); });
    }

    void emitReadyRead()
    {
        emit readyRead();
    }

protected:
    void doSetupChildProcess();

private:
    int m_handleMaster, m_handleSlave;
    QString m_handleSlaveName;
};

class UnixPtyProcess : public IPtyProcess
{
public:
    UnixPtyProcess();
    virtual ~UnixPtyProcess();

    virtual bool startProcess(const QString &shellPath, QStringList environment, qint16 cols, qint16 rows,
                              const QString &workingDirectory = QString());
    virtual bool resize(qint16 cols, qint16 rows);
    virtual bool kill();
    virtual PtyType type();
    virtual QString dumpDebugInfo();
    virtual QIODevice *notifier();
    virtual QByteArray readAll();
    virtual qint64 write(const QByteArray &byteArray);
    virtual bool isAvailable();
    void moveToThread(QThread *targetThread);

private:
    ShellProcess m_shellProcess;
    QSocketNotifier *m_readMasterNotify;
    QByteArray m_shellReadBuffer;

};

#endif // UNIXPTYPROCESS_H
