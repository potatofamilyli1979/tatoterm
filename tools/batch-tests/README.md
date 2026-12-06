## 多主机批量执行 e2e（P1-5）

`batch_e2e.cpp` 直接驱动 `app/batchrunner.*`，连脚本拉起来的私有 sshd；
不经过 GUI 对话框。3 个目标都指向同一个 sshd（只是名字不同），覆盖：

1. 3 台并发跑 `echo BATCH-OK`，全部成功、退出码 0、输出正确；
2. 一个目标指向关闭的端口 → 只有它失败，其余成功，错误原因非空；
3. `sleep 8` + 2 秒超时 → 标成超时；
4. `sleep 20` 跑起来后取消 → 结果全部标成已取消。

```bash
tools/build_against_app.sh tools/batch-tests/batch_e2e.cpp /tmp/batch_e2e
tools/batch-tests/run_batch_e2e.sh
```

脚本会 `mktemp` 一个隔离 HOME/XDG，生成一次性 host key/client key，把
127.0.0.1 的 host key 写进临时 known_hosts，结束清理。依赖 `sshd` 和
`openssh-sftp-server`（sshd 配置里仍然带 Subsystem，虽然批量执行不用 SFTP）。

界面（勾选主机、二次确认、结果表/输出详情）靠截图验证；调度逻辑由这个
e2e 覆盖。
