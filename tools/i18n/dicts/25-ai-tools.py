"""第二十五批：AI 工具调用 + 审批（P1-8）。

EN 逐条手写；TW 用台湾用语（工具、審批、唯讀、執行、工作階段、資訊）。
"""

EN = {
    "请求执行只读工具：%1": "Requesting read-only tool: %1",
    "你是 TatoTerm 的内置运维助手，帮助用户排查 Linux、网络和服务配置问题。"
    "回答用中文，简洁直接；需要用户自己执行命令时放进 ```bash 代码块，一次给一条可执行命令。"
    "不要编造不存在的包名或参数；信息不足时先问清楚，不要猜目标环境。"
    "上下文里的系统信息来自实际探测，可以信任。":
        "You are TatoTerm's built-in operations assistant, helping users troubleshoot Linux, network, "
        "and service configuration issues. Answer in Chinese, concise and direct; when the user needs to "
        "run a command themselves, put it in a ```bash code block, one executable command at a time. Do "
        "not invent package names or parameters; ask when information is insufficient, and do not guess "
        "the target environment. System information in the context comes from real probes and can be "
        "trusted.",
    "工具参数不合法：%1": "Invalid tool parameters: %1",
    "工具 %1 的参数不合法：%2。请修正参数，或直接基于已有信息回答。":
        "Invalid parameters for tool %1: %2. Fix them, or answer from the information you have.",
    "AI 工具审批": "AI tool approval",
    "AI 请求在目标机上执行只读工具：%1": "The AI requests a read-only tool on the target: %1",
    "（未说明）": "(not specified)",
    "原因：%1\n\n将在目标机上执行：\n%2": "Reason: %1\n\nWill run on the target:\n%2",
    "工具参数：\n%1": "Tool arguments:\n%1",
    "批准执行": "Approve and run",
    "拒绝": "Deny",
    "已拒绝执行工具 %1。": "Denied running tool %1.",
    "用户拒绝执行工具 %1。不要再次请求同一个工具；请基于已有信息回答，或说明还缺少什么信息。":
        "The user denied running tool %1. Do not request the same tool again; answer from the "
        "information you have or say what is missing.",
    "当前会话不支持执行工具。": "This session does not support running tools.",
    "正在执行工具 %1…": "Running tool %1…",
    "工具结果：\n%1": "Tool result:\n%1",
    "工具调用轮数过多，已停止。请把问题拆小后再试。":
        "Too many tool rounds; stopped. Split the question into smaller parts and try again.",
    "把工具结果交回 AI 继续分析…": "Sending the tool result back to the AI…",
    "【用户最初的问题】\n%1\n\n【工具结果】\n%2\n\n请基于工具结果继续回答。"
    "如果还需要工具，继续按 ```tool 格式一次请求一个；不需要就给出最终回答。":
        "[The user's original question]\n%1\n\n[Tool result]\n%2\n\nContinue answering based on the tool "
        "result. If you still need a tool, request one at a time in the ```tool format; otherwise give "
        "the final answer.",
    "没有找到可识别的工具请求。": "No recognizable tool request found.",
    "read_file 的 path 必须是绝对路径。": "read_file path must be absolute.",
    "check_service 的 name 不合法。": "check_service name is invalid.",
    "诊断命令不在只读白名单内（只允许单条、无管道/重定向/写操作）。":
        "The diagnostic command is not on the read-only allowlist (single command only; no pipes, "
        "redirects, or writes).",
    "不认识的工具：%1": "Unknown tool: %1",
    "工具 %1 已执行：%2（退出码 %3）\n": "Tool %1 finished: %2 (exit code %3)\n",
    "完成": "done",
    "失败": "failed",
    "\n…（输出过长，已截断）": "\n…(output truncated)",
    "已有一个 AI 工具在执行，等它结束再试。":
        "Another AI tool is already running; wait for it to finish.",
    "工具没有返回结果。": "The tool returned no result.",
    "当前会话不支持在目标机上执行工具；AI 工具调用只对 SSH 会话开放。":
        "This session cannot run tools on the target; AI tool calls are only available in SSH sessions.",
}

TW = {
    "请求执行只读工具：%1": "請求執行唯讀工具：%1",
    "你是 TatoTerm 的内置运维助手，帮助用户排查 Linux、网络和服务配置问题。"
    "回答用中文，简洁直接；需要用户自己执行命令时放进 ```bash 代码块，一次给一条可执行命令。"
    "不要编造不存在的包名或参数；信息不足时先问清楚，不要猜目标环境。"
    "上下文里的系统信息来自实际探测，可以信任。":
        "你是 TatoTerm 的內建維運助手，協助使用者排查 Linux、網路和服務設定問題。"
        "回答用中文，簡潔直接；需要使用者自己執行指令時放進 ```bash 程式碼區塊，一次給一條可執行指令。"
        "不要編造不存在的套件名稱或參數；資訊不足時先問清楚，不要猜目標環境。"
        "上下文裡的系統資訊來自實際探測，可以信任。",
    "工具参数不合法：%1": "工具參數不合法：%1",
    "工具 %1 的参数不合法：%2。请修正参数，或直接基于已有信息回答。":
        "工具 %1 的參數不合法：%2。請修正參數，或直接依已知資訊回答。",
    "AI 工具审批": "AI 工具審批",
    "AI 请求在目标机上执行只读工具：%1": "AI 請求在目標機上執行唯讀工具：%1",
    "（未说明）": "（未說明）",
    "原因：%1\n\n将在目标机上执行：\n%2": "原因：%1\n\n將在目標機上執行：\n%2",
    "工具参数：\n%1": "工具參數：\n%1",
    "批准执行": "批准執行",
    "拒绝": "拒絕",
    "已拒绝执行工具 %1。": "已拒絕執行工具 %1。",
    "用户拒绝执行工具 %1。不要再次请求同一个工具；请基于已有信息回答，或说明还缺少什么信息。":
        "使用者拒絕執行工具 %1。不要再次請求同一個工具；請依已知資訊回答，或說明還缺少什麼資訊。",
    "当前会话不支持执行工具。": "目前工作階段不支援執行工具。",
    "正在执行工具 %1…": "正在執行工具 %1…",
    "工具结果：\n%1": "工具結果：\n%1",
    "工具调用轮数过多，已停止。请把问题拆小后再试。":
        "工具呼叫輪數過多，已停止。請把問題拆小後再試。",
    "把工具结果交回 AI 继续分析…": "把工具結果交回 AI 繼續分析…",
    "【用户最初的问题】\n%1\n\n【工具结果】\n%2\n\n请基于工具结果继续回答。"
    "如果还需要工具，继续按 ```tool 格式一次请求一个；不需要就给出最终回答。":
        "【使用者最初的問題】\n%1\n\n【工具結果】\n%2\n\n請依工具結果繼續回答。"
        "如果還需要工具，繼續按 ```tool 格式一次請求一個；不需要就給出最終回答。",
    "没有找到可识别的工具请求。": "沒有找到可辨識的工具請求。",
    "read_file 的 path 必须是绝对路径。": "read_file 的 path 必須是絕對路徑。",
    "check_service 的 name 不合法。": "check_service 的 name 不合法。",
    "诊断命令不在只读白名单内（只允许单条、无管道/重定向/写操作）。":
        "診斷指令不在唯讀白名單內（只允許單條、無管線/重導向/寫入操作）。",
    "不认识的工具：%1": "不認識的工具：%1",
    "工具 %1 已执行：%2（退出码 %3）\n": "工具 %1 已執行：%2（退出碼 %3）\n",
    "完成": "完成",
    "失败": "失敗",
    "\n…（输出过长，已截断）": "\n…（輸出過長，已截斷）",
    "已有一个 AI 工具在执行，等它结束再试。":
        "已有一個 AI 工具在執行，等它結束再試。",
    "工具没有返回结果。": "工具沒有回傳結果。",
    "当前会话不支持在目标机上执行工具；AI 工具调用只对 SSH 会话开放。":
        "目前工作階段不支援在目標機上執行工具；AI 工具呼叫只對 SSH 工作階段開放。",
}
