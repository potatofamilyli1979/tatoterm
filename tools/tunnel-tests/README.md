# 端口转发持久化端到端

P1-1 的验证脚手架：真的 `SshSession`，连一个由脚本拉起来的私有 sshd，验
"连接配置里的规则 → 连上自动启动"这条链，而不是直接调
`SshTunnelManager::addRule()`。

```bash
tools/build_against_app.sh tools/tunnel-tests/tunnel_e2e.cpp /tmp/tunnel_e2e
tools/tunnel-tests/run_tunnel_e2e.sh
```

覆盖：

- **本地转发**：规则放进 `SshConnectParams.tunnelRules`（模拟连接配置里保存
  的那份），`SshSession` 连上后自动启动；经 `127.0.0.1:<port>` 发一段数据，
  通过 SSH 通道到达本机回声服务并原样回来。
- **动态 SOCKS5**：自己说一遍无认证握手 + IPv4 CONNECT，确认动态转发真的
  能连到目标。
- **远程转发**：固定远端端口（本机 sshd），连上后等 sshd 确认监听，再从
  `127.0.0.1:<port>` 回显。

脚本负责：

- 非 root 起 sshd（临时 host key / authorized_keys、随机端口）；
- 隔离 `HOME` / `XDG_DATA_HOME` / `XDG_CONFIG_HOME`；
- 把 host key 预先写进隔离的 `known_hosts`——`SshSession` 的指纹确认是
  阻塞式弹窗，测试里没人点，未记录的主机会把测试挂死。

规则 JSON 往返、合法性、坏数据退化在 `tools/unit-tests/tunnel_rules.cpp`。
