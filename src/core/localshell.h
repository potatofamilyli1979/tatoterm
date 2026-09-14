#pragma once

#include <QString>

namespace localshell
{
// 本地终端要启动的那个 shell 的**绝对路径**。
//
// 必须是绝对路径：Windows 的 ConPTY 后端(ptyqt/conptyprocess.cpp)在
// startProcess() 里就会拒掉相对路径——它给 CreateProcessW 的 lpApplicationName
// 传 NULL、靠命令行解析，相对路径会按当前工作目录去找，行为不可预期。Unix 那边
// 本来给的也一直是绝对路径。
//
// 取法：
//   Linux   —— $SHELL，没有就 /bin/bash（跟移植前一致）
//   Windows —— PowerShell 7 (pwsh.exe) > Windows PowerShell > %COMSPEC%(cmd.exe)
QString path();

// 显示用的短名，用作终端标签页的初始标题：Linux 上是 "bash"，Windows 上是
// "powershell"（去掉 .exe 后缀）。
QString displayName();
} // namespace localshell
