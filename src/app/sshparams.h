#pragma once

#include "core/connectionprofile.h"
#include "ssh/sshworker.h"
#include "terminal/sshsession.h"

class ProfileStore;
class CredentialStore;

// 把 ConnectionProfile 拼成 SshSession 需要的参数（凭据从系统密钥链取）。
// 原来这段写在 SessionWindow::createSessionForProfile() 里；批量执行也要
// 同一套（代理/跳板机/密码/密钥），抽出来保证两条路不会各写一份、慢慢分叉。
SshConnectParams sshSessionParamsFromProfile(const ConnectionProfile &profile, ProfileStore *store,
                                             CredentialStore *credentials);

// SshSession 的参数 → SshWorker 的参数。加密私钥口令也是在这里从密钥链读的。
// SshSession 构造函数和批量执行共用。
SshWorker::ConnectParams sshWorkerParamsFromSessionParams(const SshConnectParams &params,
                                                          CredentialStore *credentials);
