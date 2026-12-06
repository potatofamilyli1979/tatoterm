"""第二十批：命令片段 / 运行手册（P1-3）。

EN 逐条手写；TW 用台湾用语（指令、終端機、儲存、新增、複製、剪貼簿、分享）。
"""

EN = {
    # ---------- CommandPalette ----------
    "片段": "Snippets",
    "搜索连接 / 知识库 / 片段 / 动作…（group:xxx proto:ssh）":
        "Search connections, knowledge base, snippets, and actions… (group:xxx proto:ssh)",

    # ---------- SessionWindow ----------
    "管理命令片段…": "Manage snippets…",
    "保存、参数化、插入终端": "Save, parameterize, and insert into the terminal",
    "命令片段": "Command snippets",
    "当前没有终端标签，命令已复制到剪贴板。":
        "No terminal tab is open; the command was copied to the clipboard.",
    "命令片段 · %1": "Command snippet · %1",

    # ---------- SnippetDialog ----------
    "命令里可以用 {{变量}} 或 {{变量:默认值}}；插入只写进终端输入行，不自动执行。"
    "片段存在本地，要共享给团队用「存到知识库」再设共享范围。":
        "Command templates can use {{variable}} or {{variable:default}}. Inserting only writes to the "
        "terminal input line; nothing runs automatically. Snippets are stored locally — to share one "
        "with your team, use Save to knowledge base and set its sharing scope there.",
    "过滤片段…": "Filter snippets…",
    "新建": "New",
    "片段名称（必填）": "Snippet name (required)",
    "标签，空格分隔": "Tags, space-separated",
    "一句话说明（可选）": "One-line description (optional)",
    "保存": "Save",
    "删除": "Delete",
    "插入终端": "Insert into terminal",
    "复制命令": "Copy command",
    "存到知识库…": "Save to knowledge base…",
    "关闭": "Close",
    "名称和命令都不能为空。": "Name and command cannot be empty.",
    "已保存。": "Saved.",
    "删除片段": "Delete snippet",
    "要删除「%1」吗？本地删除，不影响已经存到知识库的内容。":
        "Delete \"%1\"? This only removes the local snippet; copies already in the knowledge base "
        "are unaffected.",
    "已删除。": "Deleted.",
    "先保存这个片段（名称和命令都要填）。":
        "Save this snippet first (both the name and the command are required).",
    "已插入到终端输入行。": "Inserted into the terminal input line.",
    "当前没有可插入的终端，先切到一个终端标签。":
        "There is no terminal to insert into; switch to a terminal tab first.",
    "命令还是空的。": "The command is still empty.",
    "已复制到剪贴板。": "Copied to the clipboard.",
    "没有接上知识库。": "The knowledge base is not connected.",
    "已存到知识库；在知识库里设置共享范围就能给团队看。":
        "Saved to the knowledge base; set its sharing scope there to show it to your team.",

    # ---------- SnippetPrompt ----------
    "填写片段参数 · %1": "Snippet parameters · %1",
    "插入到终端输入行，不会自动执行。":
        "Inserts into the terminal input line; nothing runs automatically.",
    "取消": "Cancel",
    "插入": "Insert",

    # ---------- SnippetStore ----------
    "片段文件不是合法的 JSON": "The snippet file is not valid JSON",
    "建不了片段目录 %1": "Could not create the snippet directory %1",
    "名称和命令都不能为空": "Name and command cannot be empty",
    "片段不存在": "The snippet does not exist",

    # ---------- TerminalSessionBase ----------
    "还没有片段": "No snippets yet",
    "还有 %1 条…": "%1 more…",
}

TW = {
    "片段": "片段",
    "搜索连接 / 知识库 / 片段 / 动作…（group:xxx proto:ssh）":
        "搜尋連線、知識庫、片段與動作…（group:xxx proto:ssh）",
    "管理命令片段…": "管理指令片段…",
    "保存、参数化、插入终端": "儲存、參數化、插入終端機",
    "命令片段": "指令片段",
    "当前没有终端标签，命令已复制到剪贴板。":
        "目前沒有終端機分頁，指令已複製到剪貼簿。",
    "命令片段 · %1": "指令片段 · %1",
    "命令里可以用 {{变量}} 或 {{变量:默认值}}；插入只写进终端输入行，不自动执行。"
    "片段存在本地，要共享给团队用「存到知识库」再设共享范围。":
        "指令裡可以用 {{變數}} 或 {{變數:預設值}}；插入只寫進終端機輸入行，不自動執行。"
        "片段存在本機，要分享給團隊請用「存到知識庫」再設分享範圍。",
    "过滤片段…": "過濾片段…",
    "新建": "新增",
    "片段名称（必填）": "片段名稱（必填）",
    "标签，空格分隔": "標籤，空格分隔",
    "一句话说明（可选）": "一句話說明（選填）",
    "保存": "儲存",
    "删除": "刪除",
    "插入终端": "插入終端機",
    "复制命令": "複製指令",
    "存到知识库…": "存到知識庫…",
    "关闭": "關閉",
    "名称和命令都不能为空。": "名稱和指令都不能為空。",
    "已保存。": "已儲存。",
    "删除片段": "刪除片段",
    "要删除「%1」吗？本地删除，不影响已经存到知识库的内容。":
        "要刪除「%1」嗎？只刪本機片段，不影響已經存到知識庫的內容。",
    "已删除。": "已刪除。",
    "先保存这个片段（名称和命令都要填）。":
        "先儲存這個片段（名稱和指令都要填）。",
    "已插入到终端输入行。": "已插入到終端機輸入行。",
    "当前没有可插入的终端，先切到一个终端标签。":
        "目前沒有可插入的終端機，先切到一個終端機分頁。",
    "命令还是空的。": "指令還是空的。",
    "已复制到剪贴板。": "已複製到剪貼簿。",
    "没有接上知识库。": "沒有接上知識庫。",
    "已存到知识库；在知识库里设置共享范围就能给团队看。":
        "已存到知識庫；在知識庫裡設定分享範圍就能給團隊看。",
    "填写片段参数 · %1": "填寫片段參數 · %1",
    "插入到终端输入行，不会自动执行。": "插入到終端機輸入行，不會自動執行。",
    "取消": "取消",
    "插入": "插入",
    "片段文件不是合法的 JSON": "片段檔案不是合法的 JSON",
    "建不了片段目录 %1": "建不了片段目錄 %1",
    "名称和命令都不能为空": "名稱和指令都不能為空",
    "片段不存在": "片段不存在",
    "还没有片段": "還沒有片段",
    "还有 %1 条…": "還有 %1 條…",
}
