# TatoTerm

跨平台终端 + 远程连接工具：本地终端、SSH（SFTP / 端口转发 / 系统探测 / 会话监控）、
RDP、VNC、SPICE，外加知识库、团队、账号同步、远程协助和内置 AI 助手。

## 功能一览

- **终端**：本地 shell 与 SSH 会话、分屏、远程文件管理、跟随 cd
- **端口转发**：本地 / 远程 / 动态 SOCKS5，规则跟着会话走
- **系统探测**：连上 SSH 自动识别发行版、内核、包管理器
- **会话监控**：状态栏 CPU / 内存 / 磁盘 / 网速（无 agent，走 SSH 采样）
- **远程桌面**：RDP / VNC / SPICE，带远端标识（证书 / 桌面名 / 分辨率）
- **AI 助手**：OpenAI 兼容接口，终端上下文、解释报错、命令建议（只插入不执行）
- **知识库**：Markdown 编辑、分类/标签、共享到团队、跨设备同步
- **团队与消息**：成员管理、邀请/申请、站内消息
- **远程协助**：把终端会话共享给队友

## 构建

Qt 6 + C++17，Linux 为当前主要平台（Windows 移植在推进）。依赖、目录结构和设计
决策见 [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build.sh          # 生成 deb 包（需要 cpack）
```

单元测试在 `tools/unit-tests/`，跑法见该目录的 README；不需要服务端，也不需要真机。

## 服务端

账号同步、团队、知识库共享、客户端升级这些功能依赖服务端。**服务端代码在独立的
私有仓库**：<https://github.com/potatofamilyli1979/tatoterm-server>（本仓库不包含
`server/`）。协议与数据模型说明见 [`docs/SERVER_ARCHITECTURE.md`](docs/SERVER_ARCHITECTURE.md)。

## 文档

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)——技术选型、目录结构、各阶段实现记录
- [`docs/SERVER_ARCHITECTURE.md`](docs/SERVER_ARCHITECTURE.md)——同步协议与数据模型
- [`docs/REMOTE_ASSIST.md`](docs/REMOTE_ASSIST.md)——远程协助
- [`docs/PORTING_WINDOWS.md`](docs/PORTING_WINDOWS.md)——Windows 移植
