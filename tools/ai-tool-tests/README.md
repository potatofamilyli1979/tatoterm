## AI 工具执行 e2e（P1-8）

`ai_tool_e2e.cpp` 起一个 `SshSession`，连脚本拉起来的私有 sshd，然后调
`SshSession::runAssistantTool()`：它用 `BatchRunner` 另开一条短 exec 连接，
不占用终端/监控/SFTP 的 channel。覆盖：

1. `printf 'TOOL-E2E\n'; id -un` → 退出码 0、输出含标记和用户名；
2. 一个不存在的命令 → 传输成功、退出码 127、stderr 也回传。

```bash
tools/build_against_app.sh tools/ai-tool-tests/ai_tool_e2e.cpp /tmp/ai_tool_e2e
tools/ai-tool-tests/run_ai_tool_e2e.sh
```

审批弹窗是界面，不放进 e2e：逻辑是"批准才调用 runner"。只读白名单和协议
解析在 `tools/unit-tests/ai_tools.cpp`。
