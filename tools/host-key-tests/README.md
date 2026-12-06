## 主机指纹变化 e2e（P2 安全）

`host_key_e2e.cpp` 直接驱动 `SshWorker`，验证"同一 host:port 的 host key
换掉之后"能报 Changed 并拿到旧指纹。

脚本流程：

1. 生成 host key A/B 和一次性 client key，用 A 起 sshd，`ssh-keyscan` 把 A
   写进 known_hosts；
2. 停掉 sshd，把配置里的 HostKey 换成 B，在同一端口重启；
3. 测试进程拿仍是 A 的 known_hosts 去连，期待
   `hostKeyConfirmationNeeded(Changed, newB, oldA, host, port)`；模拟用户
   拒绝，连接应以"用户拒绝了服务器指纹"失败。

```bash
tools/build_against_app.sh tools/host-key-tests/host_key_e2e.cpp /tmp/host_key_e2e
tools/host-key-tests/run_host_key_e2e.sh
```

依赖 `sshd`，用 `mktemp` 隔离 HOME/known_hosts，结束清理。
