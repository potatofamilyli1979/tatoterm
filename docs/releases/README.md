# 发布说明

每个版本发布前在这里写一份 `<tag>.md`（例如 `v0.9.1.md`），内容会同时用于：

- GitHub Release 的正文（`.github/workflows/build-macos.yml` 在 tag 触发时读取 `docs/releases/<tag>.md`）；
- 服务端 `Release.notes`（客户端的升级窗口里展示）。

写法：按「新功能 / 修复 / 已知限制」分段，面向用户，不写内部实现细节。打包前确认文件存在，否则 tag 触发的 Release 会因为找不到 notes 失败。
