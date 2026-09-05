#pragma once

#include <QString>

// 所有协议共享的连接生命周期状态机——具体的重连语义(SSH 重跑子进程 /
// RDP 走 FreeRDP 自动重连 / SPICE 按通道重建)由各协议自己实现，但对外
// 暴露的状态、以及 tab 标记/状态栏怎么表现，统一走这一套。
//
// 完整的状态转换规则(退避重连次数、指纹变化阻断等)是 Phase 5 的工作，
// 见 docs/ARCHITECTURE.md；Phase 0 只用到 Connected/Closed 两个值
// (本地终端没有"连接"过程)。
enum class ConnectionState
{
    Connecting,
    Connected,
    Reconnecting,
    Failed,
    Closed,
};

QString connectionStateLabel(ConnectionState state);
