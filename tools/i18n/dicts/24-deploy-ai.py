"""第二十四批：AI 生成部署计划（P1-7）。

EN 逐条手写；TW 用台湾用语（產生、計畫、目標機、設定、驗證）。
"""

EN = {
    "AI 没有返回内容。": "The AI returned no content.",
    "AI 返回的不是合法 JSON：%1": "The AI response is not valid JSON: %1",
    "AI 返回的 JSON 不是对象。": "The AI response is not a JSON object.",
    "计划校验失败：%1": "Plan validation failed: %1",
    "AI 生成部署计划": "Generate deployment plan with AI",
    "生成中… 已收到 %1 字符": "Generating… %1 characters received",
    "生成失败：%1": "Generation failed: %1",
    "描述你想部署什么，AI 只生成 JSON 计划；生成后先检查，再回部署面板"
    "生成计划并二次确认执行。":
        "Describe what to deploy; the AI only generates a JSON plan. Review it, then go back to the "
        "deployment panel to generate a plan and confirm before applying.",
    "去设置": "Open settings",
    "目标机 facts（会一起发给 AI）": "Target facts (sent to the AI)",
    "（还没有探测到目标机信息）": "(No target facts detected yet)",
    "需求": "Request",
    "例如：在选中的机器上装 nginx，写 /etc/nginx/conf.d/app.conf "
    "反代到 127.0.0.1:8080，然后启动并设置开机自启。":
        "e.g. Install nginx on the selected hosts, write a reverse proxy config to "
        "/etc/nginx/conf.d/app.conf for 127.0.0.1:8080, then start and enable it at boot.",
    "生成计划": "Generate plan",
    "停止": "Stop",
    "还没有生成": "Not generated yet",
    "模型原始输出": "Raw model output",
    "生成的 JSON 会显示在这里": "The generated JSON will appear here",
    "使用这个计划": "Use this plan",
    "关闭": "Close",
    "AI 助手还没配置：去 设置 › AI 助手 填接口地址、模型和 API key，"
    "然后再回来生成。":
        "The AI assistant is not configured. Go to Settings › AI Assistant and enter the endpoint, "
        "model, and API key, then come back.",
    "未配置 AI 服务": "AI service not configured",
    "先写一句需求。": "Write a request first.",
    "正在请求模型…": "Requesting the model…",
    "已停止": "Stopped",
    "重新生成": "Regenerate",
    "校验通过：%1（%2 步）。检查无误后点「使用这个计划」。":
        "Validation passed: %1 (%2 steps). Review it, then click \"Use this plan\".",
    "AI 生成…": "Generate with AI…",
    "用自然语言描述需求，AI 生成 JSON 计划；只生成，不执行":
        "Describe what you need; the AI generates a JSON plan. It only generates, never executes.",
    "先勾选至少一台主机，AI 需要知道目标环境。":
        "Select at least one host so the AI knows the target environment.",
    ": 还没有系统探测信息": ": no system facts detected yet",
    "AI 计划已填入；先检查 JSON，再点「生成计划」。":
        "The AI plan has been inserted; review the JSON, then click \"Generate plan\".",
}

TW = {
    "AI 没有返回内容。": "AI 沒有回傳內容。",
    "AI 返回的不是合法 JSON：%1": "AI 回傳的不是合法 JSON：%1",
    "AI 返回的 JSON 不是对象。": "AI 回傳的 JSON 不是物件。",
    "计划校验失败：%1": "計畫驗證失敗：%1",
    "AI 生成部署计划": "用 AI 產生部署計畫",
    "生成中… 已收到 %1 字符": "產生中… 已收到 %1 字元",
    "生成失败：%1": "產生失敗：%1",
    "描述你想部署什么，AI 只生成 JSON 计划；生成后先检查，再回部署面板"
    "生成计划并二次确认执行。":
        "描述你想部署什麼，AI 只產生 JSON 計畫；產生後先檢查，再回部署面板產生計畫並二次確認執行。",
    "去设置": "去設定",
    "目标机 facts（会一起发给 AI）": "目標機 facts（會一起送給 AI）",
    "（还没有探测到目标机信息）": "（還沒有偵測到目標機資訊）",
    "需求": "需求",
    "例如：在选中的机器上装 nginx，写 /etc/nginx/conf.d/app.conf "
    "反代到 127.0.0.1:8080，然后启动并设置开机自启。":
        "例如：在選取的主機上裝 nginx，寫一個反向代理設定到 /etc/nginx/conf.d/app.conf，"
        "目標是 127.0.0.1:8080，然後啟動並設定開機自啟。",
    "生成计划": "產生計畫",
    "停止": "停止",
    "还没有生成": "還沒有產生",
    "模型原始输出": "模型原始輸出",
    "生成的 JSON 会显示在这里": "產生的 JSON 會顯示在這裡",
    "使用这个计划": "使用這個計畫",
    "关闭": "關閉",
    "AI 助手还没配置：去 设置 › AI 助手 填接口地址、模型和 API key，"
    "然后再回来生成。":
        "AI 助手還沒設定：去 設定 › AI 助手 填介面位址、模型和 API key，然後再回來產生。",
    "未配置 AI 服务": "未設定 AI 服務",
    "先写一句需求。": "先寫一句需求。",
    "正在请求模型…": "正在請求模型…",
    "已停止": "已停止",
    "重新生成": "重新產生",
    "校验通过：%1（%2 步）。检查无误后点「使用这个计划」。":
        "驗證通過：%1（%2 步）。檢查無誤後點「使用這個計畫」。",
    "AI 生成…": "用 AI 產生…",
    "用自然语言描述需求，AI 生成 JSON 计划；只生成，不执行":
        "用自然語言描述需求，AI 產生 JSON 計畫；只產生，不執行",
    "先勾选至少一台主机，AI 需要知道目标环境。":
        "先勾選至少一台主機，AI 需要知道目標環境。",
    ": 还没有系统探测信息": "：還沒有系統偵測資訊",
    "AI 计划已填入；先检查 JSON，再点「生成计划」。":
        "AI 計畫已填入；先檢查 JSON，再點「產生計畫」。",
}
