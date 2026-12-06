#include "app/sshparams.h"

#include "core/credentialstore.h"
#include "core/profilestore.h"
#include "ssh/sshjumpauth.h"
#include "ssh/sshkeymanager.h"

SshConnectParams sshSessionParamsFromProfile(const ConnectionProfile &profile, ProfileStore *store,
                                             CredentialStore *credentials)
{
    SshConnectParams params;
    params.host = profile.host;
    params.port = profile.port != 0 ? profile.port : 22;
    params.username = profile.username;
    if (profile.authMethod == SshAuthMethod::PrivateKey) {
        params.privateKeyPath = profile.privateKeyPath;
    } else if (profile.authMethod == SshAuthMethod::Password && !profile.credentialRef.isEmpty()
               && credentials != nullptr) {
        params.password = credentials->loadSync(profile.credentialRef);
    }
    params.loginCommand = profile.loginCommand;
    params.displayName = profile.name;
    // 保存下来的端口转发规则：连上之后由 SshSession 自动启动。
    params.tunnelRules = tunnelRulesFromOptions(profile.protocolOptions);
    // 代理（SOCKS5 / HTTP CONNECT）——配置存在 protocol_options 里（见
    // core/proxyconfig.h），密码单独进系统密钥链、不跟着账号同步走。
    params.proxy = proxyConfigFromOptions(profile.protocolOptions);
    if (params.proxy.isEnabled() && !params.proxy.credentialRef.isEmpty() && credentials != nullptr)
        params.proxyPassword = credentials->loadSync(params.proxy.credentialRef);
    // **代理与跳板机二选一**：libssh 的 SSH_OPTIONS_FD 只能替掉"连目标那一跳"
    // 的 socket，它内部的 ProxyJump 是自己另开连接、不经过我们的代理。两条都
    // 配着时以代理为准（sshworker.cpp 里还有一层兜底日志），这里就不把跳板机
    // 参数传下去。
    if (!params.proxy.isEnabled() && profile.jumpHostId != 0 && store != nullptr) {
        if (const auto jump = store->findProfile(profile.jumpHostId)) {
            params.hasJumpHost = true;
            params.jumpHost = jump->host;
            params.jumpPort = jump->port != 0 ? jump->port : 22;
            params.jumpUsername = jump->username;
            if (jump->authMethod == SshAuthMethod::PrivateKey) {
                params.jumpPrivateKeyPath = jump->privateKeyPath;
            } else if (jump->authMethod == SshAuthMethod::Password && !jump->credentialRef.isEmpty()
                       && credentials != nullptr) {
                params.jumpPassword = credentials->loadSync(jump->credentialRef);
            }
        }
    }
    return params;
}

SshWorker::ConnectParams sshWorkerParamsFromSessionParams(const SshConnectParams &params,
                                                          CredentialStore *credentials)
{
    SshWorker::ConnectParams wp;
    wp.host = params.host;
    wp.port = params.port != 0 ? params.port : 22;
    wp.username = params.username;
    wp.privateKeyPath = params.privateKeyPath;
    wp.knownHostsPath = params.knownHostsPath;
    if (!params.privateKeyPath.isEmpty() && credentials != nullptr)
        wp.keyPassphrase = credentials->loadSync(sshkeymanager::passphraseRef(params.privateKeyPath));
    wp.password = params.password;
    wp.loginCommand = params.loginCommand;
    wp.proxy = params.proxy;
    wp.proxyPassword = params.proxyPassword;
    if (params.hasJumpHost) {
        wp.jumpHost = sshJumpTarget(params.jumpUsername, params.jumpHost, params.jumpPort);
        wp.jumpPrivateKeyPath = params.jumpPrivateKeyPath;
        wp.jumpPassword = params.jumpPassword;
    }
    wp.cols = 80;
    wp.rows = 24;
    return wp;
}
