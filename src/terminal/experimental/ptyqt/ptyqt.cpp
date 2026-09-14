#include "ptyqt.h"
#include <utility>

// Windows 上**只有 ConPTY**，没拷上游的 winptyprocess.*：那条路要额外链一个
// winpty 第三方库(还得随包分发它的 agent exe)，而 ConPTY 是系统自带的，
// 我们支持的最低版本 Win10 1809 本来就有。见 VENDORED.md。
#ifdef Q_OS_WIN
#include "conptyprocess.h"
#endif

#ifdef Q_OS_UNIX
#include "unixptyprocess.h"
#endif

IPtyProcess *PtyQt::createPtyProcess(IPtyProcess::PtyType ptyType)
{
    switch (ptyType)
    {
#ifdef Q_OS_WIN
    case IPtyProcess::PtyType::ConPty:
        return new ConPtyProcess();
        break;
#endif
#ifdef Q_OS_UNIX
    case IPtyProcess::PtyType::UnixPty:
        return new UnixPtyProcess();
        break;
#endif
    case IPtyProcess::PtyType::AutoPty:
    default:
        break;
    }

#ifdef Q_OS_WIN
    // 上游在 ConPTY 不可用时退回 WinPty。这里没有那条退路，直接给出 ConPty
    // 对象——它的 startProcess() 会因为 isAvailable() 为假而失败，并把
    // "需要 Windows 10 1809 及以上"这句话放进 lastError()，调用方
    // (TermWidget::start)本来就会把 lastError() 打出来。比返回 nullptr 让
    // 调用方空指针崩溃要好。
    return new ConPtyProcess();
#endif
#ifdef Q_OS_UNIX
    return new UnixPtyProcess();
#endif
}
