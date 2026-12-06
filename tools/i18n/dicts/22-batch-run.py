"""第二十二批：多主机批量执行（P1-5）。

EN 逐条手写；TW 用台湾用语（批次、主機、指令、連線、逾時）。
"""

EN = {
    "排队中": "Queued",
    "运行中": "Running",
    "成功": "Success",
    "失败": "Failed",
    "超时": "Timed out",
    "已取消": "Cancelled",
    "批量执行": "Batch run",
    "执行中…": "Running…",
    "已完成 %1 / %2": "%1 / %2 done",
    "再次执行": "Run again",
    "选主机、写同一条命令，按并发数一起跑。每台的退出码和输出会收在下面，"
    "主机指纹未确认的会直接失败（先用普通连接确认一次）。":
        "Pick hosts and one command; they run concurrently. Exit codes and output are collected below. "
        "Hosts whose key fingerprint is unconfirmed fail immediately — confirm them with a normal "
        "connection first.",
    "目标主机（仅 SSH）": "Targets (SSH only)",
    "过滤主机…": "Filter hosts…",
    "全选": "Select all",
    "全不选": "Select none",
    "命令（在每台机器上通过登录 shell 执行）": "Command (run through the login shell on each host)",
    "并发": "Concurrency",
    "单台超时": "Timeout per host",
    " 秒": " s",
    "开始执行": "Start",
    "取消": "Cancel",
    "还没有执行": "Not run yet",
    "主机": "Host",
    "状态": "Status",
    "退出码": "Exit code",
    "耗时": "Duration",
    "输出": "Output",
    "选中一行看完整输出": "Select a row to see the full output",
    "关闭": "Close",
    "分组：%1": "Group: %1",
    "先勾选至少一台主机。": "Select at least one host first.",
    "命令不能为空。": "The command cannot be empty.",
    "确认批量执行": "Confirm batch run",
    "将在 %1 台主机上执行：\n\n%2\n\n每台的退出码和输出会收集到下面的表里。继续吗？":
        "Run this on %1 hosts:\n\n%2\n\nExit codes and output will be collected below. Continue?",
    "选中的连接都不在了。": "None of the selected connections exist anymore.",
    "准备执行…": "Preparing…",
    "%1 秒": "%1 s",
    "\n（输出过长，已截断）": "\n(output truncated)",
    "这一台还没有结果。": "No result for this host yet.",
    "批量执行还在进行，关闭窗口会取消所有任务。继续吗？":
        "The batch run is still in progress; closing the window cancels every task. Continue?",
    "连接已断开": "Connection closed",
    "超过 %1 秒没有结束": "did not finish within %1 seconds",
    "勾选多台 SSH 主机，执行同一条命令": "Select multiple SSH hosts and run the same command",
    "批量执行…": "Batch run…",
    "在选中的多台主机上跑同一条命令": "Run the same command on multiple hosts",
    "主机指纹未确认（%1）。批量执行不会自动接受，请先用普通连接确认这台主机。":
        "The host key is unconfirmed (%1). A batch run will not accept it automatically; confirm this "
        "host with a normal connection first.",
    "执行命令失败：%1": "Failed to run the command: %1",
    "读取命令输出失败：%1": "Failed to read command output: %1",
}

TW = {
    "排队中": "排隊中",
    "运行中": "執行中",
    "成功": "成功",
    "失败": "失敗",
    "超时": "逾時",
    "已取消": "已取消",
    "批量执行": "批次執行",
    "执行中…": "執行中…",
    "已完成 %1 / %2": "已完成 %1 / %2",
    "再次执行": "再次執行",
    "选主机、写同一条命令，按并发数一起跑。每台的退出码和输出会收在下面，"
    "主机指纹未确认的会直接失败（先用普通连接确认一次）。":
        "選主機、寫同一條指令，依並行數一起執行。每台的退出碼與輸出會收集在下面，"
        "主機指紋未確認的會直接失敗（先用一般連線確認一次）。",
    "目标主机（仅 SSH）": "目標主機（僅 SSH）",
    "过滤主机…": "過濾主機…",
    "全选": "全選",
    "全不选": "全不選",
    "命令（在每台机器上通过登录 shell 执行）": "指令（在每台機器上透過登入 shell 執行）",
    "并发": "並行",
    "单台超时": "單台逾時",
    " 秒": " 秒",
    "开始执行": "開始執行",
    "取消": "取消",
    "还没有执行": "還沒有執行",
    "主机": "主機",
    "状态": "狀態",
    "退出码": "退出碼",
    "耗时": "耗時",
    "输出": "輸出",
    "选中一行看完整输出": "選取一列看完整輸出",
    "关闭": "關閉",
    "分组：%1": "群組：%1",
    "先勾选至少一台主机。": "先勾選至少一台主機。",
    "命令不能为空。": "指令不能為空。",
    "确认批量执行": "確認批次執行",
    "将在 %1 台主机上执行：\n\n%2\n\n每台的退出码和输出会收集到下面的表里。继续吗？":
        "將在 %1 台主機上執行：\n\n%2\n\n每台的退出碼與輸出會收集到下面的表裡。繼續嗎？",
    "选中的连接都不在了。": "選取的連線都不在了。",
    "准备执行…": "準備執行…",
    "%1 秒": "%1 秒",
    "\n（输出过长，已截断）": "\n（輸出過長，已截斷）",
    "这一台还没有结果。": "這一台還沒有結果。",
    "批量执行还在进行，关闭窗口会取消所有任务。继续吗？":
        "批次執行還在進行，關閉視窗會取消所有任務。繼續嗎？",
    "连接已断开": "連線已中斷",
    "超过 %1 秒没有结束": "超過 %1 秒沒有結束",
    "勾选多台 SSH 主机，执行同一条命令": "勾選多台 SSH 主機，執行同一條指令",
    "批量执行…": "批次執行…",
    "在选中的多台主机上跑同一条命令": "在選取的多台主機上跑同一條指令",
    "主机指纹未确认（%1）。批量执行不会自动接受，请先用普通连接确认这台主机。":
        "主機指紋未確認（%1）。批次執行不會自動接受，請先用一般連線確認這台主機。",
    "执行命令失败：%1": "執行指令失敗：%1",
    "读取命令输出失败：%1": "讀取指令輸出失敗：%1",
}
