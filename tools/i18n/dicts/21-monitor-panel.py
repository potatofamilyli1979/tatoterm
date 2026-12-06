"""第二十一批：监控增强（P1-4）—— 监控面板、阈值告警、状态栏入口。

EN 逐条手写；TW 用台湾用语（記憶體、磁碟、網路、程序、閾值、警示、監控）。
"""

EN = {
    "CPU": "CPU",
    "内存": "Memory",
    "磁盘": "Disk",
    "网络": "Network",
    "正在采样…": "Sampling…",
    "会话监控 · %1": "Session monitor · %1",
    "数据走这条 SSH 连接上的只读采样（/proc + df + ps），目标机不需要装任何东西；"
    "曲线保留最近约 10 分钟。":
        "Read-only sampling over this SSH connection (/proc + df + ps); nothing needs to be installed "
        "on the target. The charts keep about the last 10 minutes.",
    "挂载点": "Mount points",
    "已用 / 总量": "Used / total",
    "使用率": "Usage",
    "Top CPU 进程": "Top CPU processes",
    "Top 内存进程": "Top memory processes",
    "PID": "PID",
    "进程": "Process",
    "告警阈值": "Alert thresholds",
    "CPU %1% ≥ 阈值 %2%": "CPU %1% ≥ threshold %2%",
    "内存 %1% ≥ 阈值 %2%": "Memory %1% ≥ threshold %2%",
    "磁盘 %1% ≥ 阈值 %2%": "Disk %1% ≥ threshold %2%",
    "点击查看监控曲线、挂载点和 Top 进程": "Click for monitor charts, mount points, and top processes",
    "%1 已达到 %2%（告警阈值 %3%）。": "%1 reached %2% (alert threshold %3%).",
    "%1 · 监控告警": "%1 · Monitor alert",
}

TW = {
    "内存": "記憶體",
    "磁盘": "磁碟",
    "网络": "網路",
    "正在采样…": "正在取樣…",
    "会话监控 · %1": "工作階段監控 · %1",
    "数据走这条 SSH 连接上的只读采样（/proc + df + ps），目标机不需要装任何东西；"
    "曲线保留最近约 10 分钟。":
        "透過這條 SSH 連線做唯讀取樣（/proc + df + ps），目標機不需要安裝任何東西；"
        "曲線保留最近約 10 分鐘。",
    "挂载点": "掛載點",
    "已用 / 总量": "已用 / 總量",
    "使用率": "使用率",
    "Top CPU 进程": "Top CPU 程序",
    "Top 内存进程": "Top 記憶體程序",
    "进程": "程序",
    "告警阈值": "警示閾值",
    "CPU %1% ≥ 阈值 %2%": "CPU %1% ≥ 閾值 %2%",
    "内存 %1% ≥ 阈值 %2%": "記憶體 %1% ≥ 閾值 %2%",
    "磁盘 %1% ≥ 阈值 %2%": "磁碟 %1% ≥ 閾值 %2%",
    "点击查看监控曲线、挂载点和 Top 进程": "點擊查看監控曲線、掛載點與 Top 程序",
    "%1 已达到 %2%（告警阈值 %3%）。": "%1 已達到 %2%（警示閾值 %3%）。",
    "%1 · 监控告警": "%1 · 監控警示",
}
