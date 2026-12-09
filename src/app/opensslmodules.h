#pragma once

#include <QString>

// OpenSSL 3 把 MD4 放进了 legacy provider；RDP 的 NLA/CredSSP 走 NTLM，
// NTLM 需要 MD4。Windows 的 vcpkg 把 provider 编成独立 legacy.dll，macOS
// Homebrew 是 legacy.dylib，Linux 是 legacy.so，打包后都不一定在系统默认
// 模块目录里。这里按平台找应用自带的 ossl-modules/，找到就设置
// OPENSSL_MODULES；用户已经设置过则不动。
namespace opensslmodules
{
// 给定 appDir（applicationDirPath），返回第一个包含 legacy.* provider 的
// 候选目录；找不到返回空。纯路径判断，不做环境变量修改，便于单测。
QString findProviderDirectory(const QString &appDir);

// 启动时调一次。已设置 OPENSSL_MODULES 时直接返回。
void configure();
} // namespace opensslmodules
