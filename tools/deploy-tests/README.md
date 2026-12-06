## 部署引擎 e2e（P1-6）

`deploy_e2e.cpp` 驱动 `DeployRunner`，连脚本拉起来的私有 sshd；计划里是
一个文件步骤 + 一个命令步骤（都在 `/tmp`，不需要 root），覆盖：

1. plan 看到文件缺失 → `CHANGE`；
2. apply → 文件写入、命令执行，两步 `CHANGED`；
3. 再 apply → 全部 `SKIPPED`（幂等）；
4. rollback → 删除本次新建的文件、执行命令 undo；
5. 预置 `original` 内容后 apply → rollback 从备份恢复 `original`。

```bash
tools/build_against_app.sh tools/deploy-tests/deploy_e2e.cpp /tmp/deploy_e2e
tools/deploy-tests/run_deploy_e2e.sh
```

脚本用 `mktemp` 隔离 HOME/XDG，生成一次性 host/client key，结束后清理。
`package` / `service` 步骤的真实执行需要 root，单测只验证生成的脚本内容；
真机上用部署面板时会走 `sudo -n`（没有免密 sudo 就明确失败）。
